//
//  MVTrackAnalyzer.mm
//  foo_vis_milkdrop
//

#import "MVTrackAnalyzer.h"
#import "MVConfig.h"
#include "../fb2k_sdk.h"
#include <foobar2000/helpers/input_helpers.h>
#include "../Core/VJDirectorCore.h"

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <exception>
#include <vector>

namespace {

// Downmixes chunks to mono and box-averages them by `factor` on the fly (the
// same decimation analyzeTrack does), carrying the partial sum across chunks.
class MonoDecimator {
public:
    explicit MonoDecimator(size_t factor) : m_factor(factor) {}

    void reserve(size_t outputFrames) { m_out.reserve(outputFrames); }

    template <typename Sample>
    void push(const Sample *data, size_t frames, unsigned channels) {
        for (size_t i = 0; i < frames; i++) {
            double sum = 0;
            for (unsigned c = 0; c < channels; c++) sum += (double)data[i * channels + c];
            double mono = sum / (double)channels;
            m_sum += std::isfinite(mono) ? mono : 0.0;
            if (++m_count == m_factor) {
                m_out.push_back((float)(m_sum / (double)m_factor));
                m_sum = 0;
                m_count = 0;
            }
        }
    }

    size_t factor() const { return m_factor; }
    const std::vector<float> &samples() const { return m_out; }

private:
    size_t m_factor;
    double m_sum = 0;
    size_t m_count = 0;
    std::vector<float> m_out;
};

// Margin over kMaxAnalysedSeconds before a decode is given up, for files that
// report a shorter length than they decode to.
constexpr double kDecodeLimitSeconds = vj::kMaxAnalysedSeconds + 60.0;

std::shared_ptr<const vj::TrackMap> MVDecodeAndAnalyze(const char *path, uint32_t subsong,
                                                       abort_callback_impl &abort) {
    auto aborted = [&abort] { return abort.is_aborting() || g_mvShutDown.load(); };

    input_helper input;
    input.open(service_ptr_t<file>(), make_playable_location(path, subsong),
               input_flag_no_seeking | input_flag_no_looping, abort);

    double lengthSeconds = 0;
    try {
        file_info_impl info;
        input.get_info(subsong, info, abort);
        lengthSeconds = info.get_length();
    } catch (const exception_aborted &) {
        throw;
    } catch (const std::exception &) {
        lengthSeconds = 0;   // unknown length: no reserve
    }

    audio_chunk_impl chunk;
    std::unique_ptr<MonoDecimator> decimator;
    unsigned rate = 0;
    double decodedSeconds = 0;
    while (true) {
        if (aborted()) return nullptr;
        if (!input.run(chunk, abort)) break;
        if (chunk.is_empty()) continue;
        const unsigned chunkRate = chunk.get_srate();
        const unsigned channels = chunk.get_channels();
        if (!decimator) {
            rate = chunkRate;
            const size_t factor = (size_t)std::max(1L, std::lround((double)rate / vj::kInternalRate));
            decimator = std::make_unique<MonoDecimator>(factor);
            if (lengthSeconds > 0 && lengthSeconds <= kDecodeLimitSeconds)
                decimator->reserve((size_t)std::ceil(lengthSeconds * (double)rate / (double)factor) + 1);
        } else if (chunkRate != rate) {
            return nullptr;   // sample rate changed mid-stream
        }
        const size_t frames = chunk.get_sample_count();
        decimator->push(chunk.get_data(), frames, channels);
        decodedSeconds += (double)frames / (double)rate;
        if (decodedSeconds > kDecodeLimitSeconds) return nullptr;
    }
    if (!decimator || decimator->samples().empty() || aborted()) return nullptr;

    const size_t factor = decimator->factor();
    const std::vector<float> &mono = decimator->samples();
    auto map = std::make_shared<vj::TrackMap>(
        vj::analyzeTrack(mono.data(), mono.size(), (double)rate / (double)factor, aborted));
    if (aborted()) return nullptr;
    return map;
}

} // namespace

@implementation MVTrackAnalyzer {
    dispatch_queue_t _queue;
    std::shared_ptr<abort_callback_impl> _abort;   // running job's, main thread
    MVTrackAnalysisCompletion _completion;         // latest request's, main thread only
    uint64_t _generation;                          // main thread
    BOOL _shutDown;
}

+ (instancetype)shared {
    static MVTrackAnalyzer *shared;
    static dispatch_once_t once;
    dispatch_once(&once, ^{ shared = [[MVTrackAnalyzer alloc] init]; });
    return shared;
}

- (instancetype)init {
    if ((self = [super init])) {
        dispatch_queue_attr_t attr =
            dispatch_queue_attr_make_with_qos_class(DISPATCH_QUEUE_SERIAL, QOS_CLASS_UTILITY, 0);
        _queue = dispatch_queue_create("foo_vis_milkdrop.track-analysis", attr);
    }
    return self;
}

- (void)analyzePath:(NSString *)path
            subsong:(uint32_t)subsong
                key:(NSString *)key
         completion:(MVTrackAnalysisCompletion)completion {
    if (_shutDown || g_mvShutDown.load()) return;
    [self cancel];

    const uint64_t generation = ++_generation;
    auto abort = std::make_shared<abort_callback_impl>();
    _abort = abort;
    _completion = [completion copy];

    // The block captures only plain values and the abort object; the
    // completion stays on the main thread.
    std::string pathUtf8 = path.UTF8String ?: "";
    NSString *keyCopy = [key copy];
    NSString *fileName = path.lastPathComponent ?: @"";
    std::string fileNameUtf8 = fileName.UTF8String ?: "";
    __weak MVTrackAnalyzer *weakSelf = self;
    dispatch_async(_queue, ^{
        if (abort->is_aborting() || g_mvShutDown.load()) return;
        const auto start = std::chrono::steady_clock::now();
        std::shared_ptr<const vj::TrackMap> map;
        try {
            map = MVDecodeAndAnalyze(pathUtf8.c_str(), subsong, *abort);
        } catch (const exception_aborted &) {
            map = nullptr;
        } catch (const std::exception &e) {
            map = nullptr;
            if (!abort->is_aborting() && !g_mvShutDown.load())
                FB2K_console_formatter() << "[MilkDrop Visualizer] Could not analyse " << fileNameUtf8.c_str()
                                         << ": " << e.what();
        }
        // A cancelled, superseded or shut-down job never reaches the main thread.
        if (abort->is_aborting() || g_mvShutDown.load()) return;

        if (map) {
            const long ms = (long)std::chrono::duration_cast<std::chrono::milliseconds>(
                                std::chrono::steady_clock::now() - start).count();
            char bpm[32];
            snprintf(bpm, sizeof bpm, "%.1f", map->bpm);
            FB2K_console_formatter() << "[MilkDrop Visualizer] Analysed " << fileNameUtf8.c_str() << ": " << bpm
                                     << " BPM, " << (unsigned)map->drops.size() << " drops, steady kick "
                                     << (map->steadyKick ? "yes" : "no") << " (" << ms << " ms)";
        }

        dispatch_async(dispatch_get_main_queue(), ^{
            MVTrackAnalyzer *strongSelf = weakSelf;
            if (strongSelf) [strongSelf mv_finishGeneration:generation key:keyCopy map:map];
        });
    });
}

// Main thread.
- (void)mv_finishGeneration:(uint64_t)generation key:(NSString *)key map:(std::shared_ptr<const vj::TrackMap>)map {
    if (_shutDown || g_mvShutDown.load() || generation != _generation || !_completion) return;
    MVTrackAnalysisCompletion completion = _completion;
    _completion = nil;
    _abort.reset();
    completion(key, map);
}

- (void)cancel {
    if (_abort) _abort->abort();
    _abort.reset();
    _completion = nil;
    ++_generation;   // a result already queued for the main thread is dropped
}

- (void)shutdown {
    if (_shutDown) return;
    _shutDown = YES;
    [self cancel];
}

@end
