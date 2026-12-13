#include "TestHarness.h"
#include "SyntheticTrack.h"
#include "../src/Core/MonoDecimatorCore.h"
#include "../src/Core/TrackAnalysisCore.h"

#include <cmath>
#include <cstring>
#include <functional>
#include <vector>

namespace {

const std::function<bool()> kNever = [] { return false; };

// The box average analyzeTrack used before MonoDecimator existed.
std::vector<float> referenceDecimate(const std::vector<float> &mono, size_t factor) {
    std::vector<float> x(mono.size() / factor);
    for (size_t i = 0; i < x.size(); i++) {
        double s = 0;
        for (size_t k = 0; k < factor; k++) {
            float v = mono[i * factor + k];
            s += std::isfinite(v) ? v : 0.0f;
        }
        x[i] = (float)(s / (double)factor);
    }
    return x;
}

bool sameBits(const std::vector<float> &a, const std::vector<float> &b) {
    return a.size() == b.size() && (a.empty() || std::memcmp(a.data(), b.data(), a.size() * sizeof(float)) == 0);
}

std::vector<float> pseudoRandom(size_t n, uint32_t seed) {
    std::vector<float> v(n);
    for (size_t i = 0; i < n; i++) {
        seed = seed * 1664525u + 1013904223u;
        v[i] = (float)((double)(seed >> 8) / (double)(1u << 24) * 2.0 - 1.0);
    }
    return v;
}

std::vector<float> decimateInChunks(const std::vector<float> &in, size_t factor, unsigned channels,
                                    const std::vector<size_t> &chunkFrames) {
    vj::MonoDecimator d(factor);
    const size_t frames = in.size() / channels;
    size_t pos = 0, c = 0;
    while (pos < frames) {
        size_t n = std::min(chunkFrames[c++ % chunkFrames.size()], frames - pos);
        d.push(in.data() + pos * channels, n, channels);
        pos += n;
    }
    return d.samples();
}

bool sameMap(const vj::TrackMap &a, const vj::TrackMap &b) {
    if (a.bpm != b.bpm || std::fabs(a.durationSeconds - b.durationSeconds) > 1e-4 || a.barStarts != b.barStarts ||
        a.phraseOffset != b.phraseOffset || a.kick != b.kick || a.biggestDrop != b.biggestDrop ||
        a.textureBars != b.textureBars || a.introEndBar != b.introEndBar || a.outroStartBar != b.outroStartBar ||
        a.steadyKick != b.steadyKick || a.drops.size() != b.drops.size() || a.pauses.size() != b.pauses.size())
        return false;
    for (size_t i = 0; i < a.drops.size(); i++)
        if (a.drops[i].bar != b.drops[i].bar || a.drops[i].strength != b.drops[i].strength) return false;
    for (size_t i = 0; i < a.pauses.size(); i++)
        if (a.pauses[i].startBar != b.pauses[i].startBar || a.pauses[i].bars != b.pauses[i].bars) return false;
    return true;
}

} // namespace

int main() {
    g_context = "chunking";
    {
        const std::vector<float> mono = pseudoRandom(10007, 7);
        for (size_t factor : {1, 2, 3, 4}) {
            vj::MonoDecimator whole(factor);
            whole.push(mono.data(), mono.size(), 1);
            CHECK(sameBits(decimateInChunks(mono, factor, 1, {1}), whole.samples()), "chunks of 1");
            CHECK(sameBits(decimateInChunks(mono, factor, 1, {7}), whole.samples()), "chunks of 7");
            CHECK(sameBits(decimateInChunks(mono, factor, 1, {3, 1, 513, 5, 1021}), whole.samples()),
                  "odd chunk sizes");
        }
        const std::vector<float> stereo = pseudoRandom(2 * 4099, 11);
        vj::MonoDecimator whole(2);
        whole.push(stereo.data(), stereo.size() / 2, 2);
        CHECK(sameBits(decimateInChunks(stereo, 2, 2, {1, 7, 333}), whole.samples()), "stereo chunks");
    }

    g_context = "downmix";
    {
        const float stereo[] = {1.0f, 0.0f, 0.5f, -0.5f, -1.0f, 0.25f};
        vj::MonoDecimator d(1);
        d.push(stereo, 3, 2);
        CHECK(d.samples() == std::vector<float>({0.5f, 0.0f, -0.375f}), "stereo -> mean");
        const double doubles[] = {0.25, 0.75, 1.0, 0.0};
        vj::MonoDecimator e(2);
        e.push(doubles, 2, 2);
        CHECK(e.samples() == std::vector<float>({0.5f}), "double samples, factor 2");
        vj::MonoDecimator z(0);
        CHECK_EQ(z.factor(), 1, "factor clamps to 1");
    }

    g_context = "partial window";
    {
        const float mono[] = {1, 1, 1, 3, 3, 3, 5, 5};
        vj::MonoDecimator d(3);
        d.push(mono, 8, 1);
        CHECK(d.samples() == std::vector<float>({1.0f, 3.0f}), "trailing partial window dropped");
        d.push(mono, 1, 1);   // completes the carried window: 5 + 5 + 1
        CHECK(d.samples().size() == 3 && std::fabs(d.samples()[2] - 11.0f / 3.0f) < 1e-6f, "carried window");
    }

    g_context = "non-finite";
    {
        const float mono[] = {NAN, 1.0f, INFINITY, -INFINITY, 2.0f, 2.0f};
        vj::MonoDecimator d(2);
        d.push(mono, 6, 1);
        CHECK(d.samples() == std::vector<float>({0.5f, 0.0f, 2.0f}), "non-finite mono -> 0");
        const float stereo[] = {NAN, 1.0f, 0.5f, INFINITY};
        vj::MonoDecimator s(1);
        s.push(stereo, 2, 2);
        CHECK(s.samples() == std::vector<float>({0.5f, 0.25f}), "non-finite channel -> 0");
    }

    g_context = "matches the old analysis decimation";
    {
        std::vector<float> mono = pseudoRandom(44100 + 3, 5);
        mono[17] = NAN;
        mono[400] = INFINITY;
        for (size_t factor : {1, 2, 3, 4, 8}) {
            vj::MonoDecimator d(factor);
            d.push(mono.data(), mono.size(), 1);
            CHECK(sameBits(d.samples(), referenceDecimate(mono, factor)), "bit-identical to the reference loop");
        }
    }

    g_context = "analyzeTrack uses it";
    {
        SynthSpec spec;
        spec.sampleRate = 44100;
        spec.bpmStart = spec.bpmEnd = 160;
        spec.bars = 64;
        spec.kickOff = {{0, 8}, {40, 4}, {56, 8}};
        std::vector<float> audio = synthesize(spec, nullptr);
        audio.resize(audio.size() / 2 * 2);   // whole windows only, so both durations match
        vj::MonoDecimator d(vj::decimationFactor(spec.sampleRate));
        d.push(audio.data(), audio.size(), 1);
        CHECK_EQ(d.factor(), 2, "44100 Hz -> factor 2");
        vj::TrackMap direct = vj::analyzeTrack(audio.data(), audio.size(), spec.sampleRate, kNever);
        vj::TrackMap streamed = vj::analyzeTrack(d.samples().data(), d.samples().size(), 22050, kNever);
        CHECK(direct.steadyKick && !direct.barStarts.empty(), "analysis found the grid");
        CHECK(sameMap(direct, streamed), "pre-decimated input gives the same map");
    }

    TEST_MAIN_END();
}
