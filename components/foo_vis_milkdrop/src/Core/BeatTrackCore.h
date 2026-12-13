//
//  BeatTrackCore.h
//  foo_vis_milkdrop
//
//  Pure beat tracker for the structure analysis (no SDK, no AppKit): an onset
//  envelope from per-frame band energies, a tempo from its autocorrelation
//  (130-230 BPM) and beat times from a dynamic-programming tracker
//  (Ellis 2007) that follows local tempo, so a slowly drifting tempo does not
//  pull the beats off the kick over a long track.
//
//  Frame convention: onset frame t stands for time t / framesPerSecond. The
//  caller centres its analysis frames accordingly.
//

#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

namespace vj {

constexpr double kMinBpm = 130, kMaxBpm = 230;

constexpr double kOnsetFluxWeight = 0.3;    // weight of the normalised full-band flux in the onset envelope
constexpr double kOnsetLogFloor = 1e-3;     // log floor (-30 dB re the loudest low-band frame): a quiet low band (hat leakage in a kick pause) must not read as kicks
constexpr double kTempoSmoothFrames = 2.0;  // Gaussian sigma applied to the onset before the tempo autocorrelation
constexpr double kBeatTightness = 100.0;    // DP penalty weight on log(interval / period)^2
constexpr double kBeatMinInterval = 0.75;   // DP interval search range, in beat periods
constexpr double kBeatMaxInterval = 1.33;

struct BeatTrack {
    double bpm = 0;
    double confidence = 0;      // 0-1, the normalised autocorrelation peak
    std::vector<double> beats;  // seconds, increasing
};

// Per-frame onset strength: the positive log-difference of the low-band
// energy plus kOnsetFluxWeight x the full-band flux normalised to its peak.
// The result has lowBand.size() frames; missing flux frames count as zero.
inline std::vector<float> onsetEnvelope(const std::vector<float> &lowBand, const std::vector<float> &fullFlux) {
    const size_t n = lowBand.size();
    std::vector<float> onset(n, 0.0f);
    if (n == 0) return onset;

    double lowPeak = 0;
    for (float v : lowBand)
        if (std::isfinite(v)) lowPeak = std::max(lowPeak, (double)v);
    double floor = lowPeak * kOnsetLogFloor + 1e-30;
    double fluxPeak = 0;
    for (size_t t = 0; t < n && t < fullFlux.size(); t++)
        if (std::isfinite(fullFlux[t])) fluxPeak = std::max(fluxPeak, (double)fullFlux[t]);

    auto level = [&](size_t t) {
        double v = lowBand[t];
        return std::log((std::isfinite(v) && v > 0 ? v : 0.0) + floor);
    };
    double prev = level(0);
    for (size_t t = 0; t < n; t++) {
        double cur = level(t);
        double value = t > 0 ? std::max(0.0, cur - prev) : 0.0;
        prev = cur;
        if (fluxPeak > 0 && t < fullFlux.size() && std::isfinite(fullFlux[t]) && fullFlux[t] > 0)
            value += kOnsetFluxWeight * fullFlux[t] / fluxPeak;
        onset[t] = (float)value;
    }
    return onset;
}

namespace beat_detail {

// Tempo from the autocorrelation of the mean-removed onset over the lags of
// kMinBpm-kMaxBpm. Returns the period in frames (0 when none) and the
// normalised peak as confidence.
inline double estimatePeriod(const std::vector<double> &o, double fps, double *confidence) {
    *confidence = 0;
    const size_t n = o.size();
    size_t minLag = (size_t)std::floor(60.0 * fps / kMaxBpm);
    size_t maxLag = (size_t)std::ceil(60.0 * fps / kMinBpm);
    if (minLag < 2) minLag = 2;
    if (maxLag + 2 >= n || minLag > maxLag) return 0;

    // Smooth the onset so the autocorrelation peak is round enough for the
    // parabolic refinement (a raw pulse train gives a triangular peak whose
    // vertex lies between the integer lags).
    const long radius = (long)std::ceil(3 * kTempoSmoothFrames);
    std::vector<double> kernel((size_t)(2 * radius + 1));
    for (long k = -radius; k <= radius; k++)
        kernel[(size_t)(k + radius)] = std::exp(-0.5 * (k / kTempoSmoothFrames) * (k / kTempoSmoothFrames));
    std::vector<double> sm(n, 0.0);
    for (size_t t = 0; t < n; t++) {
        double s = 0;
        for (long k = -radius; k <= radius; k++) {
            long i = (long)t + k;
            if (i >= 0 && i < (long)n) s += kernel[(size_t)(k + radius)] * o[(size_t)i];
        }
        sm[t] = s;
    }

    double mean = 0;
    for (double v : sm) mean += v;
    mean /= n;
    std::vector<double> d(n);
    double energy = 0;
    for (size_t t = 0; t < n; t++) {
        d[t] = sm[t] - mean;
        energy += d[t] * d[t];
    }
    if (!(energy > 0)) return 0;
    energy /= n;

    // r[lag] for lag in [minLag - 1, maxLag + 1] so the edges can be refined.
    std::vector<double> r(maxLag + 2, 0.0);
    for (size_t lag = minLag - 1; lag <= maxLag + 1; lag++) {
        double s = 0;
        for (size_t t = 0; t + lag < n; t++) s += d[t] * d[t + lag];
        r[lag] = s / (double)(n - lag) / energy;
    }

    const double lagLo = 60.0 * fps / kMaxBpm, lagHi = 60.0 * fps / kMinBpm;
    size_t best = 0;
    for (size_t lag = minLag; lag <= maxLag; lag++) {
        if (lag < lagLo - 0.5 || lag > lagHi + 0.5) continue;
        if (best == 0 || r[lag] > r[best]) best = lag;
    }
    if (best == 0 || !(r[best] > 0)) return 0;

    double period = (double)best;
    // Parabolic refinement, accepted only for a true peak and a shift under one lag.
    double a = r[best - 1], b = r[best], c = r[best + 1];
    double denom = a - 2 * b + c;
    if (denom < 0) {
        double shift = 0.5 * (a - c) / denom;
        if (std::fabs(shift) < 1.0) period += shift;
    }
    // A refinement at the edge of the lag range must not leave the tempo range.
    period = std::min(lagHi, std::max(lagLo, period));
    *confidence = std::min(1.0, std::max(0.0, b));
    return period;
}

} // namespace beat_detail

inline BeatTrack trackBeats(const std::vector<float> &onset, double framesPerSecond) {
    BeatTrack result;
    const size_t n = onset.size();
    if (n == 0 || !(framesPerSecond > 0) || !std::isfinite(framesPerSecond)) return result;

    std::vector<double> o(n);
    for (size_t t = 0; t < n; t++) o[t] = std::isfinite(onset[t]) && onset[t] > 0 ? onset[t] : 0.0;

    double confidence = 0;
    double period = beat_detail::estimatePeriod(o, framesPerSecond, &confidence);
    result.confidence = confidence;
    if (!(period > 0)) return result;
    result.bpm = std::min(kMaxBpm, std::max(kMinBpm, 60.0 * framesPerSecond / period)); // exact range despite rounding

    // Normalise the onset by its standard deviation so the tightness weight
    // has a fixed meaning.
    double mean = 0, var = 0;
    for (double v : o) mean += v;
    mean /= n;
    for (double v : o) var += (v - mean) * (v - mean);
    double sd = std::sqrt(var / n);
    if (!(sd > 0)) return result;
    for (double &v : o) v /= sd;

    // Dynamic programming: best chain score ending in a beat at t.
    const long lo = std::max(1L, std::lround(kBeatMinInterval * period));
    const long hi = std::max(lo, std::lround(kBeatMaxInterval * period));
    std::vector<double> penalty((size_t)hi + 1, 0.0);
    for (long tau = lo; tau <= hi; tau++) {
        double l = std::log((double)tau / period);
        penalty[(size_t)tau] = kBeatTightness * l * l;
    }
    std::vector<double> score(n);
    std::vector<long> back(n, -1);
    for (size_t t = 0; t < n; t++) {
        double best = 0;
        long bestTau = -1;
        for (long tau = lo; tau <= hi && tau <= (long)t; tau++) {
            double s = score[t - (size_t)tau] - penalty[(size_t)tau];
            if (bestTau < 0 || s > best) {
                best = s;
                bestTau = tau;
            }
        }
        score[t] = o[t] + (bestTau >= 0 ? best : 0.0);
        back[t] = bestTau;
    }

    // Backtrace from the best score within the last period.
    size_t window = (size_t)std::max(1L, std::lround(period));
    size_t start = n > window ? n - window : 0;
    size_t end = start;
    for (size_t t = start; t < n; t++)
        if (score[t] > score[end]) end = t;
    std::vector<size_t> frames;
    for (long t = (long)end;;) {
        frames.push_back((size_t)t);
        if (back[(size_t)t] < 0) break;
        t -= back[(size_t)t];
    }
    std::reverse(frames.begin(), frames.end());
    result.beats.reserve(frames.size());
    for (size_t f : frames) result.beats.push_back(f / framesPerSecond);
    return result;
}

} // namespace vj
