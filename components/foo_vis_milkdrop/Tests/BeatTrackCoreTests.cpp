#include "TestHarness.h"
#include "SyntheticTrack.h"
#include "../src/Core/BeatTrackCore.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace {

constexpr int kHop = 512;
constexpr double kLowCutHz = 150.0;

// Cheap band energies for the test (no FFT): a one-pole low-pass splits the
// signal; frame t sums squares over the hop centred on t * kHop, so onset
// frame t stands for time t * kHop / sampleRate. The full-band "flux" is the
// positive frame-to-frame rise of the high-band energy.
struct Bands { std::vector<float> low, flux; };

Bands bandEnergies(const std::vector<float> &x, double sr) {
    size_t frames = x.size() / kHop;
    std::vector<double> low(frames, 0.0), high(frames, 0.0);
    double a = 1.0 - std::exp(-2.0 * 3.14159265358979323846 * kLowCutHz / sr);
    double lp = 0.0;
    for (size_t i = 0; i < x.size(); i++) {
        lp += a * (x[i] - lp);
        double hp = x[i] - lp;
        size_t frame = (i + kHop / 2) / kHop;
        if (frame >= frames) break;
        low[frame] += lp * lp;
        high[frame] += hp * hp;
    }
    Bands b;
    b.low.assign(low.begin(), low.end());
    b.flux.assign(frames, 0.0f);
    for (size_t t = 1; t < frames; t++) b.flux[t] = (float)std::max(0.0, high[t] - high[t - 1]);
    return b;
}

vj::BeatTrack track(const std::vector<float> &audio, double sr) {
    Bands b = bandEnergies(audio, sr);
    return vj::trackBeats(vj::onsetEnvelope(b.low, b.flux), sr / kHop);
}

// Every beat (4 per bar) of every complete bar, from the bar starts.
std::vector<double> trueBeats(const std::vector<double> &downbeats) {
    std::vector<double> beats;
    for (size_t i = 0; i + 1 < downbeats.size(); i++)
        for (int k = 0; k < 4; k++)
            beats.push_back(downbeats[i] + (downbeats[i + 1] - downbeats[i]) * k / 4.0);
    return beats;
}

// Largest distance from a true beat (index >= from) to its nearest tracked beat.
double worstError(const std::vector<double> &truth, const std::vector<double> &tracked, size_t from = 0) {
    if (tracked.empty()) return 1e9;
    double worst = 0;
    for (size_t i = from; i < truth.size(); i++) {
        auto it = std::lower_bound(tracked.begin(), tracked.end(), truth[i]);
        double d = 1e9;
        if (it != tracked.end()) d = std::min(d, *it - truth[i]);
        if (it != tracked.begin()) d = std::min(d, truth[i] - *(it - 1));
        worst = std::max(worst, d);
    }
    return worst;
}

bool increasing(const std::vector<double> &v) {
    for (size_t i = 1; i < v.size(); i++)
        if (!(v[i] > v[i - 1])) return false;
    return true;
}

void steady(double bpm) {
    g_context = "steady " + std::to_string((int)bpm);
    SynthSpec spec;
    spec.bpmStart = spec.bpmEnd = bpm;
    spec.bars = 64;
    std::vector<double> downbeats;
    std::vector<float> audio = synthesize(spec, &downbeats);
    vj::BeatTrack bt = track(audio, spec.sampleRate);
    double worst = worstError(trueBeats(downbeats), bt.beats);
    printf("  steady %.0f BPM: bpm %.3f, confidence %.3f, beats %zu, worst beat error %.1f ms\n",
           bpm, bt.bpm, bt.confidence, bt.beats.size(), worst * 1000);
    CHECK(std::fabs(bt.bpm - bpm) <= bpm * 0.01, "bpm within 1%");
    CHECK(worst <= 0.030, "every true beat has a tracked beat within 30 ms");
    CHECK(increasing(bt.beats), "beats increasing");
    CHECK(bt.confidence > 0.1 && bt.confidence <= 1.0, "confident");
}

} // namespace

int main() {
    g_context = "constants";
    CHECK(vj::kMinBpm == 130 && vj::kMaxBpm == 230, "tempo range");

    steady(150);
    steady(175);
    steady(205);

    {
        g_context = "drift";
        SynthSpec spec;
        spec.bpmStart = 172;
        spec.bpmEnd = 173.7;
        spec.bars = 400;
        std::vector<double> downbeats;
        std::vector<float> audio = synthesize(spec, &downbeats);
        vj::BeatTrack bt = track(audio, spec.sampleRate);
        std::vector<double> truth = trueBeats(downbeats);
        size_t from = truth.size() > 64 ? truth.size() - 64 : 0; // last 16 bars
        double worstEnd = worstError(truth, bt.beats, from);
        double worstAll = worstError(truth, bt.beats);
        printf("  drift 172->173.7 BPM: bpm %.3f, worst error last 16 bars %.1f ms, whole track %.1f ms\n",
               bt.bpm, worstEnd * 1000, worstAll * 1000);
        CHECK(worstEnd <= 0.040, "last 16 bars within 40 ms of the true beats");
        CHECK(increasing(bt.beats), "beats increasing");
    }

    {
        g_context = "kick pauses";
        SynthSpec spec;
        spec.bpmStart = spec.bpmEnd = 175;
        spec.bars = 256;
        for (int bar = 60; bar < spec.bars; bar += 64) spec.kickOff.push_back({bar, 4});
        std::vector<double> downbeats;
        std::vector<float> audio = synthesize(spec, &downbeats);
        vj::BeatTrack bt = track(audio, spec.sampleRate);
        double period = 60.0 / 175.0, maxGap = 0;
        for (size_t i = 1; i < bt.beats.size(); i++) maxGap = std::max(maxGap, bt.beats[i] - bt.beats[i - 1]);
        // Inside a pause the tracker strides at whole frames, so it may drift a
        // little; once the kick is back it must be on the beat again.
        std::vector<double> truth = trueBeats(downbeats), kicked;
        for (size_t i = 0; i < truth.size(); i++) {
            int bar = (int)(i / 4);
            bool paused = false;
            for (const auto &p : spec.kickOff) paused = paused || (bar >= p.first && bar < p.first + p.second);
            if (!paused) kicked.push_back(truth[i]);
        }
        double worstKicked = worstError(kicked, bt.beats);
        printf("  kick pauses: bpm %.3f, largest gap %.2f periods, worst beat error %.1f ms (%.1f ms outside pauses)\n",
               bt.bpm, maxGap / period, worstError(truth, bt.beats) * 1000, worstKicked * 1000);
        CHECK(!bt.beats.empty(), "beats found");
        CHECK(maxGap <= 1.5 * period, "no gap larger than 1.5 beat periods");
        CHECK(worstKicked <= 0.030, "beats with the kick within 30 ms, also right after each pause");
        CHECK(bt.beats.size() > 0 && bt.beats.back() > downbeats.back() - 2.0, "beats reach the end");
    }

    {
        g_context = "silence";
        std::vector<float> audio((size_t)(22050 * 30), 0.0f);
        vj::BeatTrack bt = track(audio, 22050);
        CHECK(bt.beats.empty() || bt.confidence < 0.1, "no confident beats in silence");
        CHECK(bt.confidence >= 0 && bt.confidence <= 1, "confidence in range");

        vj::BeatTrack empty = vj::trackBeats({}, 43.0);
        CHECK(empty.beats.empty() && empty.confidence == 0, "empty onset");
        vj::BeatTrack bad = vj::trackBeats(std::vector<float>(1000, 1.0f), 0.0);
        CHECK(bad.beats.empty(), "invalid frame rate");
        CHECK(vj::onsetEnvelope({}, {}).empty(), "empty envelope");
        CHECK_EQ(vj::onsetEnvelope({1, 2, 3}, {}).size(), 3, "envelope follows the low band; flux optional");
    }

    TEST_MAIN_END();
}
