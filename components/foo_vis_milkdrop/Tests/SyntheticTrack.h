//
//  SyntheticTrack.h
//  foo_vis_milkdrop
//
//  Test-only signal generator for the structure-analysis tests: a mono
//  psytrance-like loop (kick on every beat, rolling bass on the three
//  off-16ths, hats on the off-beats) with a linearly drifting tempo, kick
//  pauses and a hat-density change. Plain C++, deterministic per seed.
//

#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <utility>
#include <vector>

struct SynthSpec {
    double sampleRate = 22050;
    double bpmStart = 175, bpmEnd = 175;
    int bars = 200;
    std::vector<std::pair<int, int>> kickOff; /* (startBar, bars) with no kick */
    int hatsDenseFromBar = -1;
    double seconds = 0; // rendered length: 0 = from bars; otherwise pads with silence or truncates
    bool kick = true; // false: no kick and no bass anywhere (hats only)
    uint32_t seed = 1;
};

namespace synth_detail {

constexpr double kPi = 3.14159265358979323846;
constexpr double kKickHz = 50.0, kKickDecay = 0.090, kKickLength = 0.300, kKickGain = 1.0;
constexpr double kBassHz = 80.0, kBassDecay = 0.030, kBassLength = 0.080, kBassGain = 0.35;
constexpr double kHatLength = 0.030, kHatGain = 0.15;

inline void addTone(std::vector<float> &out, double sr, double start, double hz, double decay,
                    double length, double gain) {
    long first = (long)std::ceil(start * sr);
    long last = (long)std::floor((start + length) * sr);
    if (first < 0) first = 0;
    if (last >= (long)out.size()) last = (long)out.size() - 1;
    for (long i = first; i <= last; i++) {
        double t = i / sr - start;
        out[(size_t)i] += (float)(gain * std::exp(-t / decay) * std::sin(2 * kPi * hz * t));
    }
}

inline void addNoise(std::vector<float> &out, double sr, double start, double length, double gain,
                     uint32_t &state) {
    long first = (long)std::ceil(start * sr);
    long last = (long)std::floor((start + length) * sr);
    if (first < 0) first = 0;
    if (last >= (long)out.size()) last = (long)out.size() - 1;
    for (long i = first; i <= last; i++) {
        // xorshift32: portable and deterministic.
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        double white = (double)state / 4294967295.0 * 2.0 - 1.0;
        double t = i / sr - start;
        out[(size_t)i] += (float)(gain * white * (1.0 - t / length));
    }
}

} // namespace synth_detail

// Renders the track. `downbeats` (optional) receives the true bar start
// times in seconds, limited to the rendered length.
inline std::vector<float> synthesize(const SynthSpec &spec, std::vector<double> *downbeats) {
    using namespace synth_detail;
    const double sr = spec.sampleRate;
    const int totalBeats = spec.bars * 4;

    // Beat times with the tempo interpolated linearly per beat.
    std::vector<double> beatTimes;
    beatTimes.reserve((size_t)totalBeats + 1);
    double t = 0;
    for (int i = 0; i <= totalBeats; i++) {
        beatTimes.push_back(t);
        double f = totalBeats > 1 ? (double)i / (totalBeats - 1) : 0.0;
        double bpm = spec.bpmStart + (spec.bpmEnd - spec.bpmStart) * f;
        t += 60.0 / bpm;
    }
    double seconds = spec.seconds > 0 ? spec.seconds : beatTimes.back();
    std::vector<float> out((size_t)std::max(0.0, std::ceil(seconds * sr)), 0.0f);

    if (downbeats) downbeats->clear();
    uint32_t state = spec.seed ? spec.seed : 1u;
    for (int i = 0; i < totalBeats; i++) {
        double beat = beatTimes[(size_t)i];
        if (beat >= seconds) break;
        double period = beatTimes[(size_t)i + 1] - beat;
        int bar = i / 4;
        if (downbeats && i % 4 == 0) downbeats->push_back(beat);

        bool off = !spec.kick;
        for (const auto &p : spec.kickOff)
            if (bar >= p.first && bar < p.first + p.second) off = true;
        if (!off) {
            addTone(out, sr, beat, kKickHz, kKickDecay, kKickLength, kKickGain);
            for (int s = 1; s <= 3; s++)
                addTone(out, sr, beat + period * s / 4.0, kBassHz, kBassDecay, kBassLength, kBassGain);
        }
        bool dense = spec.hatsDenseFromBar >= 0 && bar >= spec.hatsDenseFromBar;
        if (dense) {
            for (int s = 0; s < 4; s++)
                addNoise(out, sr, beat + period * s / 4.0, kHatLength, kHatGain, state);
        } else {
            addNoise(out, sr, beat + period * 0.5, kHatLength, kHatGain, state);
        }
    }
    return out;
}
