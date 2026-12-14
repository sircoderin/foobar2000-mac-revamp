//
//  TrackAnalysisCore.h
//  foo_vis_milkdrop
//
//  Pure track analysis for following the music's structure (no SDK, no
//  AppKit, no frameworks): decoded mono audio in, a TrackMap out. Bars of 4
//  beats on a kick-anchored beat grid, kick presence per bar, pauses, drops
//  and the biggest drop, texture changes from a novelty curve over bars,
//  intro and outro, and a steady-kick flag that sends kick-less or unreliable
//  tracks back to the timer.
//
//  Pipeline: box-average decimation to about kInternalRate; Hann-windowed
//  kFftSize spectra every kHop samples (local radix-2 FFT, two real frames per
//  complex transform) for the band energies; vj::trackBeats on the onset
//  envelope; a beat grid built only from beats that land on a kick (refined
//  to a few ms on a low-passed energy envelope), spaced evenly across kick
//  pauses and extended through kick-less intros and outros along a line
//  fitted to the nearest anchors; then the per-bar structure rules.
//

#pragma once

#include "BeatTrackCore.h"
#include "MonoDecimatorCore.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <vector>

namespace vj {

// Input and analysis frames.
constexpr double kInternalRate = 22050;    // input decimated by max(1, round(sampleRate / kInternalRate)), box average
constexpr double kMinSampleRate = 8000;    // lower input rates are not analysed
constexpr size_t kFftSize = 2048;
constexpr size_t kHop = 512;               // analysis frame t is centred on sample t * kHop
constexpr double kKickLoHz = 35, kKickHiHz = 110;      // kick and bass
constexpr double kMidLoHz = 300, kMidHiHz = 3000;
constexpr double kHighLoHz = 4000, kHighHiHz = 11000;
constexpr double kLevelFloor = 1e-12;      // energy floor before converting to dB
constexpr size_t kAbortCheckFrames = 256;  // analysis frames between polls of the abort predicate

// Kick presence (per bar, and per beat for the grid anchors).
constexpr double kKickPercentile = 0.90;
constexpr double kKickThresholdDb = 6;     // kick when the low-band level is within this of the track's 90th percentile
constexpr double kKickMinShareDb = -20;    // ... and the low band is no more than this below the full band (a pure tone is no kick)

// Beat grid.
constexpr int kBeatsPerBar = 4;
constexpr int kAnchorFramesBefore = 1, kAnchorFramesAfter = 2;  // frames around a beat searched for its kick level
constexpr double kRefineLowPassHz = 150;   // two one-pole low-passes for the fine kick envelope
constexpr size_t kRefineBlock = 32;        // samples per fine-envelope block (~1.5 ms at 22050 Hz)
constexpr int kRefineRiseBlocks = 3;       // the kick onset is the largest dB rise over this many blocks
constexpr double kRefineWindowSec = 0.06;  // onset search, either side of the tracked beat
constexpr double kAnchorMinSpacing = 0.5;  // beat periods; closer anchors are the same kick
constexpr double kSingleStepTolerance = 0.25;  // an anchor interval within 1 +- this period is one beat
constexpr int kMinAnchors = 8;             // fewer kick-anchored beats: use the tracker's beats as they are
constexpr int kLocalPeriodSteps = 8;       // one-beat intervals each side used to count the beats in a gap
constexpr int kFitAnchors = 64;            // anchors fitted to extend the grid through intro and outro
constexpr double kGridEdgeSlack = 0.5;     // beat periods: the grid ends before duration - slack; extended beats keep this distance from anchored ones
constexpr double kGridStartSlackSec = 0.02;   // the grid starts no earlier than this before 0
constexpr int kAnchorRunBeats = 4;         // one-beat anchor steps that make a steady run
constexpr double kAnchorOnGridTolerance = 0.1;  // beats: an anchor outside a steady run must lie this close to its grid
constexpr double kFitPeriodMinRatio = 0.5, kFitPeriodMaxRatio = 2.0;  // fitted periods outside this x the median are ignored

// Structure.
constexpr int kSteadyRunBars = 4;          // intro ends at the first run of this many kick bars, outro starts after the last
constexpr int kDropMinStartBar = 2;        // a section starting before this bar has no drop (the track opens with the kick)
constexpr int kDropMinRunBars = 4;         // a section's drop is the start of its first run of this many kick bars
constexpr int kSectionMaxGapBars = 1;      // a section: kick bars with no gap longer than this
constexpr int kSectionMinBars = 16;        // a drop needs a section at least this long ...
constexpr int kSectionMinBarsAtOutro = 8;  // ... or this long when it reaches the outro start or the last bar
constexpr int kDropMinSpacingBars = 16;    // a drop closer than this to the last kept one is discarded ...
constexpr double kDropReplaceDb = 3;       // ... unless at least this much stronger, when it replaces that one
constexpr int kDropStrengthBars = 2;       // strength: full-band dB, this many bars after vs before
constexpr double kDropTieDb = 0.5;         // strengths this close to the strongest tie; the longer pause before wins
constexpr double kDropFloorPercentile = 0.10;  // a drop's "before" level is at least this percentile of the non-silent no-kick bar levels
constexpr double kSilenceGateDb = 60;      // bars this far below the 90th-percentile full-band level are silent
constexpr int kNoveltyHalfWidthBars = 8;
constexpr double kNoveltySigmaBars = 4;    // Gaussian taper of the novelty kernel, so the peak sits on the change
constexpr double kNoveltyMinStdDb = 1;     // z-score floor: a level that barely moves is not amplified into noise
constexpr double kNoveltyPercentile = 0.85;
constexpr double kTextureMinNovelty = 2.0; // absolute floor (z units, over the kick bars) for a texture peak
constexpr int kTextureMinSpacingBars = 16; // at most one texture change per this many bars
constexpr int kTextureEdgeBars = 2;        // no texture within this of a pause edge, intro end or outro start
constexpr int kTextureDropShadowBeforeBars = 8; // no texture whose snapped boundary is fewer than this many bars before a drop (director rule 5) ...
constexpr int kTextureDropShadowAfterBars = 8;  // ... or fewer than this many bars after one (the director's minimum bars between changes)
constexpr int kPhraseOffsetPasses = 4;     // texture selection and phrase offset re-run until they agree, at most this often
constexpr int kPhraseBars = 8;
constexpr int kMinBars = 32;
constexpr double kMinConfidence = 0.1;

// Box-average decimation factor for a sample rate: max(1, round(sampleRate / kInternalRate)).
inline size_t decimationFactor(double sampleRate) {
    return (size_t)std::max(1L, std::lround(sampleRate / kInternalRate));
}

struct Pause { int startBar; int bars; };
struct Drop { int bar; double strength; };          // strength: full-band dB jump, 2 bars after vs 2 before

struct TrackMap {
    double durationSeconds = 0, bpm = 0;
    std::vector<double> barStarts;                   // seconds, increasing; bar b spans [barStarts[b], barStarts[b+1])
    int phraseOffset = 0;                            // 0..7: phrase boundaries at bars where (b - phraseOffset) % 8 == 0
    std::vector<uint8_t> kick;                       // per bar, 1 = kick/bass present
    std::vector<Pause> pauses;                       // no-kick runs between introEndBar and outroStartBar
    std::vector<Drop> drops;                         // ascending by bar
    int biggestDrop = -1;                            // index into drops
    std::vector<int> textureBars;                    // ascending
    int introEndBar = 0, outroStartBar = 0;
    bool steadyKick = false;

    // -1 before the first bar; last bar after the end.
    int barAt(double seconds) const {
        if (barStarts.empty() || !(seconds >= barStarts.front())) return -1;
        return (int)(std::upper_bound(barStarts.begin(), barStarts.end(), seconds) - barStarts.begin()) - 1;
    }

    // Extrapolated with the last bar length past the end (the first before the start).
    double barStart(int bar) const {
        const int n = (int)barStarts.size();
        if (n == 0) return 0;
        if (bar >= 0 && bar < n) return barStarts[(size_t)bar];
        double length = bpm > 0 ? kBeatsPerBar * 60.0 / bpm : 0;
        if (bar >= n) {
            if (n >= 2) length = barStarts[(size_t)n - 1] - barStarts[(size_t)n - 2];
            return barStarts[(size_t)n - 1] + (bar - (n - 1)) * length;
        }
        if (n >= 2) length = barStarts[1] - barStarts[0];
        return barStarts[0] + bar * length;
    }
};

// The kPhraseBars boundary a texture bar lands on: the nearest one, ties to
// the later. The director snaps with this too (Director::textureSnapsTo).
inline int textureSnapBar(int bar, int phraseOffset) {
    const int r = ((bar - phraseOffset) % kPhraseBars + kPhraseBars) % kPhraseBars;
    return 2 * r < kPhraseBars ? bar - r : bar - r + kPhraseBars;
}

// Whether the director can play a texture change for `bar`: clear of the
// intro end, outro start and pause edges, and its snapped boundary outside
// the drop shadows (rule 5 before a drop, the minimum bars between changes
// after one).
inline bool textureBarCanFire(int bar, const TrackMap &map) {
    if (bar < map.introEndBar + kTextureEdgeBars || bar > map.outroStartBar - kTextureEdgeBars) return false;
    for (const Pause &p : map.pauses)
        if (std::abs(bar - p.startBar) <= kTextureEdgeBars || std::abs(bar - (p.startBar + p.bars)) <= kTextureEdgeBars)
            return false;
    const int snapped = textureSnapBar(bar, map.phraseOffset);
    for (const Drop &d : map.drops) {
        if (d.bar >= snapped && d.bar - snapped < kTextureDropShadowBeforeBars) return false;
        if (snapped >= d.bar && snapped - d.bar < kTextureDropShadowAfterBars) return false;
    }
    return true;
}

// Texture bars from candidates ordered strongest first: those that can fire
// (map's drops, pauses, edges and phrase offset), at most one per
// kTextureMinSpacingBars among them. Ascending; unsnapped.
inline std::vector<int> selectTextureBars(const std::vector<int> &candidatesByStrength, const TrackMap &map) {
    std::vector<int> bars;
    for (int b : candidatesByStrength) {
        if (!textureBarCanFire(b, map)) continue;
        bool spaced = true;
        for (int t : bars) spaced = spaced && std::abs(b - t) >= kTextureMinSpacingBars;
        if (spaced) bars.push_back(b);
    }
    std::sort(bars.begin(), bars.end());
    return bars;
}

// Phrase offset: where the most drops and texture bars land; ties -> the lowest.
inline int phraseOffsetFor(const std::vector<Drop> &drops, const std::vector<int> &textureBars) {
    int votes[kPhraseBars] = {};
    for (const Drop &d : drops) votes[((d.bar % kPhraseBars) + kPhraseBars) % kPhraseBars]++;
    for (int t : textureBars) votes[((t % kPhraseBars) + kPhraseBars) % kPhraseBars]++;
    int offset = 0;
    for (int o = 1; o < kPhraseBars; o++)
        if (votes[o] > votes[offset]) offset = o;
    return offset;
}

namespace analysis_detail {

constexpr double kPi = 3.14159265358979323846;

inline double toDb(double energy) { return 10.0 * std::log10(std::max(0.0, energy) + kLevelFloor); }

// Value at fraction q (0-1) of the sorted values; 0 when empty.
inline double percentile(std::vector<double> v, double q) {
    if (v.empty()) return 0;
    size_t k = (size_t)std::floor(q * (double)(v.size() - 1));
    std::nth_element(v.begin(), v.begin() + (long)k, v.end());
    return v[k];
}

inline double median(std::vector<double> v) { return percentile(std::move(v), 0.5); }

// In-place iterative radix-2 complex FFT of a power-of-two size.
class Fft {
public:
    explicit Fft(size_t n) : n_(n), rev_(n), cos_(n / 2), sin_(n / 2) {
        size_t bits = 0;
        while (((size_t)1 << bits) < n) bits++;
        for (size_t i = 0; i < n; i++) {
            size_t r = 0;
            for (size_t b = 0; b < bits; b++)
                if ((i >> b) & 1) r |= (size_t)1 << (bits - 1 - b);
            rev_[i] = r;
        }
        for (size_t k = 0; k < n / 2; k++) {
            cos_[k] = std::cos(2 * kPi * (double)k / (double)n);
            sin_[k] = -std::sin(2 * kPi * (double)k / (double)n);
        }
    }

    void transform(std::vector<double> &re, std::vector<double> &im) const {
        for (size_t i = 0; i < n_; i++)
            if (i < rev_[i]) {
                std::swap(re[i], re[rev_[i]]);
                std::swap(im[i], im[rev_[i]]);
            }
        for (size_t len = 2; len <= n_; len <<= 1) {
            const size_t half = len / 2, step = n_ / len;
            for (size_t i = 0; i < n_; i += len)
                for (size_t j = 0; j < half; j++) {
                    const double wr = cos_[j * step], wi = sin_[j * step];
                    const size_t a = i + j, b = a + half;
                    const double tr = re[b] * wr - im[b] * wi, ti = re[b] * wi + im[b] * wr;
                    re[b] = re[a] - tr;
                    im[b] = im[a] - ti;
                    re[a] += tr;
                    im[a] += ti;
                }
        }
    }

private:
    size_t n_;
    std::vector<size_t> rev_;
    std::vector<double> cos_, sin_;
};

// Non-owning view of the (decimated) input samples.
struct Samples {
    const float *data;
    size_t count;
    size_t size() const { return count; }
    bool empty() const { return count == 0; }
    float operator[](size_t i) const { return data[i]; }
};

// Per-frame band energies and full-band spectral flux.
struct Frames {
    std::vector<float> low, mid, high, full, flux;
    size_t size() const { return low.size(); }
};

// False when aborted.
inline bool computeFrames(Samples x, double rate, const std::function<bool()> &aborted,
                          Frames *out) {
    const size_t n = kFftSize, bins = n / 2 + 1;
    const size_t count = x.empty() ? 0 : (x.size() - 1) / kHop + 1;
    Frames &f = *out;
    f.low.assign(count, 0);
    f.mid.assign(count, 0);
    f.high.assign(count, 0);
    f.full.assign(count, 0);
    f.flux.assign(count, 0);

    std::vector<double> window(n);
    for (size_t i = 0; i < n; i++) window[i] = 0.5 - 0.5 * std::cos(2 * kPi * (double)i / (double)n);
    std::vector<int> band(bins, -1);  // 0 low, 1 mid, 2 high
    for (size_t k = 0; k < bins; k++) {
        double hz = (double)k * rate / (double)n;
        if (hz >= kKickLoHz && hz < kKickHiHz) band[k] = 0;
        else if (hz >= kMidLoHz && hz < kMidHiHz) band[k] = 1;
        else if (hz >= kHighLoHz && hz < kHighHiHz) band[k] = 2;
    }

    Fft fft(n);
    std::vector<double> re(n), im(n), prevMag(bins, 0.0), mag(bins);
    auto fill = [&](std::vector<double> &dst, size_t t) {
        const long start = (long)(t * kHop) - (long)(n / 2);
        for (size_t i = 0; i < n; i++) {
            long s = start + (long)i;
            dst[i] = s >= 0 && s < (long)x.size() ? x[(size_t)s] * window[i] : 0.0;
        }
    };
    auto store = [&](size_t t, auto power) {
        double e[3] = {0, 0, 0}, full = 0, flux = 0;
        for (size_t k = 0; k < bins; k++) {
            double p = power(k);
            if (k > 0) full += p;
            if (band[k] >= 0) e[band[k]] += p;
            mag[k] = std::sqrt(p);
            if (t > 0) flux += std::max(0.0, mag[k] - prevMag[k]);
        }
        prevMag.swap(mag);
        f.low[t] = (float)e[0];
        f.mid[t] = (float)e[1];
        f.high[t] = (float)e[2];
        f.full[t] = (float)full;
        f.flux[t] = (float)flux;
    };

    // Two real frames per complex transform: z = x1 + i x2.
    for (size_t t = 0; t < count; t += 2) {
        if (t % kAbortCheckFrames == 0 && aborted()) return false;
        fill(re, t);
        if (t + 1 < count) fill(im, t + 1);
        else std::fill(im.begin(), im.end(), 0.0);
        fft.transform(re, im);
        store(t, [&](size_t k) {
            size_t m = (n - k) % n;
            double a = 0.5 * (re[k] + re[m]), b = 0.5 * (im[k] - im[m]);
            return a * a + b * b;
        });
        if (t + 1 < count)
            store(t + 1, [&](size_t k) {
                size_t m = (n - k) % n;
                double a = 0.5 * (im[k] + im[m]), b = 0.5 * (re[m] - re[k]);
                return a * a + b * b;
            });
    }
    return true;
}

// dB energy of the low-passed signal per kRefineBlock samples, for placing
// kicks more finely than the analysis frames allow.
inline std::vector<double> fineKickEnvelope(Samples x, double rate) {
    const double a = 1.0 - std::exp(-2 * kPi * kRefineLowPassHz / rate);
    std::vector<double> db(x.size() / kRefineBlock);
    double lp1 = 0, lp2 = 0;
    for (size_t blk = 0; blk < db.size(); blk++) {
        double e = 0;
        for (size_t i = blk * kRefineBlock; i < (blk + 1) * kRefineBlock; i++) {
            lp1 += a * (x[i] - lp1);
            lp2 += a * (lp1 - lp2);
            e += lp2 * lp2;
        }
        db[blk] = toDb(e);
    }
    return db;
}

// The kick onset near `beat`: the start of the largest fine-envelope rise
// within kRefineWindowSec. Returns `beat` when the envelope is too short.
inline double refineBeat(double beat, const std::vector<double> &fineDb, double rate) {
    const double blocksPerSecond = rate / (double)kRefineBlock;
    long first = std::max((long)kRefineRiseBlocks, (long)std::ceil((beat - kRefineWindowSec) * blocksPerSecond));
    long last = std::min((long)fineDb.size() - 1, (long)std::floor((beat + kRefineWindowSec) * blocksPerSecond));
    long best = -1;
    double bestRise = 0;
    for (long k = first; k <= last; k++) {
        double rise = fineDb[(size_t)k] - fineDb[(size_t)(k - kRefineRiseBlocks)];
        if (best < 0 || rise > bestRise) {
            best = k;
            bestRise = rise;
        }
    }
    if (best < 0) return beat;
    return (double)(best - kRefineRiseBlocks + 1) / blocksPerSecond;
}

// Least-squares line time = c + p * index through (index, time) pairs.
inline void fitLine(const std::vector<int> &idx, const std::vector<double> &t, size_t from, size_t to, double *c,
                    double *p) {
    double n = (double)(to - from), si = 0, st = 0, sii = 0, sit = 0;
    for (size_t k = from; k < to; k++) {
        si += idx[k];
        st += t[k];
        sii += (double)idx[k] * idx[k];
        sit += idx[k] * t[k];
    }
    double denom = n * sii - si * si;
    *p = denom > 0 ? (n * sit - si * st) / denom : 0;
    *c = (st - *p * si) / n;
}

struct Grid {
    std::vector<double> beats;
    int barPhase = 0;      // index of the first beat that starts a bar
    double period = 0;     // median beat period, seconds
};

// The beat grid: kick-anchored beats, evenly spaced across gaps, extended
// through the kick-less start and end. Falls back to the tracker's beats.
inline Grid beatGrid(const BeatTrack &bt, const Frames &frames, double fps, const std::vector<double> &fineDb,
                     double rate, double duration) {
    Grid grid;
    if (bt.beats.empty() || !(bt.bpm > 0)) return grid;
    const double period0 = 60.0 / bt.bpm;
    grid.beats = bt.beats;
    grid.period = period0;

    // Kick level at each tracked beat.
    const long nFrames = (long)frames.size();
    std::vector<double> level(bt.beats.size()), share(bt.beats.size());
    for (size_t i = 0; i < bt.beats.size(); i++) {
        long f = std::lround(bt.beats[i] * fps);
        double low = 0, full = 0;
        for (long g = std::max(0L, f - kAnchorFramesBefore); g <= std::min(nFrames - 1, f + kAnchorFramesAfter); g++)
            if (frames.low[(size_t)g] >= low) {
                low = frames.low[(size_t)g];
                full = frames.full[(size_t)g];
            }
        level[i] = toDb(low);
        share[i] = toDb(low) - toDb(full);
    }
    const double kickLevel = percentile(level, kKickPercentile) - kKickThresholdDb;

    std::vector<double> candidates;
    for (size_t i = 0; i < bt.beats.size(); i++) {
        if (level[i] < kickLevel || share[i] < kKickMinShareDb) continue;
        double t = refineBeat(bt.beats[i], fineDb, rate);
        if (!candidates.empty() && t - candidates.back() < kAnchorMinSpacing * period0) continue;
        candidates.push_back(t);
    }
    auto isSingle = [&](const std::vector<double> &a, size_t j) {  // a[j-1] -> a[j] is one beat
        return std::fabs((a[j] - a[j - 1]) / period0 - 1.0) < kSingleStepTolerance;
    };
    std::vector<double> singles;
    for (size_t j = 1; j < candidates.size(); j++)
        if (isSingle(candidates, j)) singles.push_back(candidates[j] - candidates[j - 1]);
    const double period = singles.empty() ? period0 : median(singles);

    // A lone low-band hit (a boom or tom in a breakdown) must not bend the
    // grid: an anchor in a run of fewer than kAnchorRunBeats one-beat steps
    // is kept only when it lies on the grid of the nearest steady run (the
    // previous one, else the next one).
    std::vector<size_t> runStart(candidates.size()), runLength(candidates.size());
    for (size_t i = 0; i < candidates.size();) {
        size_t e = i + 1;
        while (e < candidates.size() && isSingle(candidates, e)) e++;
        for (size_t k = i; k < e; k++) {
            runStart[k] = i;
            runLength[k] = e - i;
        }
        i = e;
    }
    auto steady = [&](size_t i) { return runLength[i] >= (size_t)kAnchorRunBeats; };
    std::vector<double> anchors;
    for (size_t i = 0; i < candidates.size(); i++) {
        if (!steady(i)) {
            long ref = -1;
            for (long k = (long)runStart[i] - 1; k >= 0 && ref < 0; k--)
                if (steady((size_t)k)) ref = k;
            for (size_t k = runStart[i] + runLength[i]; k < candidates.size() && ref < 0; k++)
                if (steady(k)) ref = (long)k;
            if (ref >= 0) {
                double beatsAway = std::fabs(candidates[i] - candidates[(size_t)ref]) / period;
                if (std::fabs(beatsAway - std::round(beatsAway)) > kAnchorOnGridTolerance) continue;
            }
        }
        anchors.push_back(candidates[i]);
    }
    const size_t A = anchors.size();
    if (A < (size_t)kMinAnchors) return grid;
    auto single = [&](size_t j) { return isSingle(anchors, j); };

    // Inside: anchors kept, gaps re-spaced evenly with the local beat count.
    std::vector<double> beats{anchors[0]};
    std::vector<int> anchorIndex{0};
    for (size_t i = 1; i < A; i++) {
        const double gap = anchors[i] - anchors[i - 1];
        long count = 1;
        if (!single(i)) {
            std::vector<double> local;
            for (size_t j = i - 1; j >= 1 && local.size() < (size_t)kLocalPeriodSteps; j--)
                if (single(j)) local.push_back(anchors[j] - anchors[j - 1]);
            size_t before = local.size();
            for (size_t j = i + 1; j < A && local.size() < before + (size_t)kLocalPeriodSteps; j++)
                if (single(j)) local.push_back(anchors[j] - anchors[j - 1]);
            count = std::max(1L, std::lround(gap / (local.empty() ? period : median(local))));
        }
        for (long k = 1; k < count; k++) beats.push_back(anchors[i - 1] + gap * (double)k / (double)count);
        beats.push_back(anchors[i]);
        anchorIndex.push_back((int)beats.size() - 1);
    }

    // Outside: along lines fitted to the first and last anchors.
    auto sanePeriod = [&](double p) { return p > kFitPeriodMinRatio * period && p < kFitPeriodMaxRatio * period ? p : period; };
    const size_t fit = std::min(A, (size_t)kFitAnchors);
    double c, p;
    fitLine(anchorIndex, anchors, 0, fit, &c, &p);
    p = sanePeriod(p);
    std::vector<double> head;
    for (int j = -1;; j--) {
        double t = c + p * j;
        if (!(t > -kGridStartSlackSec)) break;  // no phantom beat in the silence before the music
        if (t < beats.front() - kGridEdgeSlack * p) head.push_back(t);
    }
    std::reverse(head.begin(), head.end());
    fitLine(anchorIndex, anchors, A - fit, A, &c, &p);
    p = sanePeriod(p);
    for (int j = anchorIndex.back() + 1;; j++) {
        double t = c + p * j;
        if (!(t < duration - kGridEdgeSlack * p)) break;
        if (t > beats.back() + kGridEdgeSlack * p) beats.push_back(t);
    }
    beats.insert(beats.begin(), head.begin(), head.end());
    for (int &k : anchorIndex) k += (int)head.size();
    if (!beats.empty() && beats.front() < 0) beats.front() = 0;

    // Bar phase: the beat position (mod 4) where the kick most often returns
    // after a bar or more without it; ties -> 0. With no return at all the
    // first kick starts a bar.
    int votes[kBeatsPerBar] = {0, 0, 0, 0};
    for (size_t i = 0; i < A; i++) {
        int missing = i == 0 ? anchorIndex[0] : anchorIndex[i] - anchorIndex[i - 1] - 1;
        if (missing >= kBeatsPerBar) votes[anchorIndex[i] % kBeatsPerBar]++;
    }
    int phase = 0;
    if (*std::max_element(votes, votes + kBeatsPerBar) == 0) phase = anchorIndex[0] % kBeatsPerBar;
    for (int k = 1; k < kBeatsPerBar; k++)
        if (votes[k] > votes[phase]) phase = k;

    grid.beats = beats;
    grid.barPhase = phase;
    // Mean period over the anchored span (the median of single intervals is
    // quantised to the fine-envelope blocks).
    const int span = anchorIndex.back() - anchorIndex.front();
    grid.period = span > 0 ? (anchors.back() - anchors.front()) / span : period;
    return grid;
}

// The strongest drop; among drops within kDropTieDb of it, the one with the
// longest pause before (then the earliest). -1 when there are none.
inline int biggestDrop(const std::vector<Drop> &drops, const std::vector<int> &pauseBefore) {
    if (drops.empty()) return -1;
    double strongest = drops[0].strength;
    for (const Drop &d : drops) strongest = std::max(strongest, d.strength);
    int best = -1;
    for (size_t i = 0; i < drops.size(); i++) {
        if (drops[i].strength < strongest - kDropTieDb) continue;
        if (best < 0 || pauseBefore[i] > pauseBefore[(size_t)best]) best = (int)i;
    }
    return best;
}

// Keeps drops at least kDropMinSpacingBars apart. In bar order, a drop closer
// than that to the last kept one is discarded, unless it is kDropReplaceDb
// or more stronger, when it replaces that one. The intro-end drop (the first
// qualifying section's, at bar introDropBar; -1 for none) is never replaced
// or discarded. pauseBefore stays parallel.
inline void spaceDrops(std::vector<Drop> *drops, std::vector<int> *pauseBefore, int introDropBar) {
    std::vector<Drop> keptDrops;
    std::vector<int> keptPauses;
    for (size_t i = 0; i < drops->size(); i++) {
        const Drop &d = (*drops)[i];
        if (!keptDrops.empty() && d.bar - keptDrops.back().bar < kDropMinSpacingBars) {
            if (keptDrops.back().bar != introDropBar && d.bar != introDropBar && d.strength - keptDrops.back().strength >= kDropReplaceDb) {
                keptDrops.back() = d;
                keptPauses.back() = (*pauseBefore)[i];
            }
            continue;
        }
        keptDrops.push_back(d);
        keptPauses.push_back((*pauseBefore)[i]);
    }
    *drops = std::move(keptDrops);
    *pauseBefore = std::move(keptPauses);
}

} // namespace analysis_detail

inline TrackMap analyzeTrack(const float *mono, size_t frames, double sampleRate,
                             const std::function<bool()> &aborted) {
    using namespace analysis_detail;
    const std::function<bool()> stop = [&] { return aborted && aborted(); };
    if (stop()) return TrackMap{};
    if (!mono || frames == 0 || !std::isfinite(sampleRate) || sampleRate < kMinSampleRate) return TrackMap{};

    TrackMap map;
    map.durationSeconds = (double)frames / sampleRate;

    // Decimate with a box average. Factor 1 with all-finite input is used in
    // place, without a copy.
    const size_t factor = decimationFactor(sampleRate);
    const double rate = sampleRate / (double)factor;
    const bool inPlace = factor == 1 && std::all_of(mono, mono + frames, [](float v) { return std::isfinite(v); });
    MonoDecimator decimator(factor);
    if (!inPlace) {
        decimator.reserve(frames / factor);
        decimator.push(mono, frames, 1);
    }
    const Samples x = inPlace ? Samples{mono, frames}
                              : Samples{decimator.samples().data(), decimator.samples().size()};

    Frames fr;
    if (!computeFrames(x, rate, stop, &fr) || stop()) return TrackMap{};
    const double fps = rate / (double)kHop;
    BeatTrack bt = trackBeats(onsetEnvelope(fr.low, fr.flux), fps);
    if (stop()) return TrackMap{};
    const std::vector<double> fineDb = fineKickEnvelope(x, rate);
    Grid grid = beatGrid(bt, fr, fps, fineDb, rate, map.durationSeconds);
    if (stop()) return TrackMap{};
    if (grid.period > 0) map.bpm = 60.0 / grid.period;

    for (size_t i = (size_t)grid.barPhase; i < grid.beats.size(); i += kBeatsPerBar)
        map.barStarts.push_back(grid.beats[i]);
    const int n = (int)map.barStarts.size();
    if (n == 0) return map;

    // Per-bar band levels from the frames whose whole window lies inside the
    // bar, so a kick on the next downbeat does not leak into a pause bar.
    const double edge = (double)kFftSize / 2 / (double)kHop;
    std::vector<double> low(n), mid(n), high(n), full(n), fullEnergy(n);
    for (int b = 0; b < n; b++) {
        long from = (long)std::ceil(map.barStart(b) * fps + edge), to = (long)std::floor(map.barStart(b + 1) * fps - edge) + 1;
        if (to <= from) {
            from = (long)std::ceil(map.barStart(b) * fps);
            to = (long)std::ceil(map.barStart(b + 1) * fps);
        }
        from = std::max(0L, std::min(from, (long)fr.size() - 1));
        to = std::max(from + 1, std::min(to, (long)fr.size()));
        double e[4] = {0, 0, 0, 0};
        for (long f = from; f < to; f++) {
            e[0] += fr.low[(size_t)f];
            e[1] += fr.mid[(size_t)f];
            e[2] += fr.high[(size_t)f];
            e[3] += fr.full[(size_t)f];
        }
        const double count = (double)(to - from);
        low[b] = toDb(e[0] / count);
        mid[b] = toDb(e[1] / count);
        high[b] = toDb(e[2] / count);
        full[b] = toDb(e[3] / count);
        fullEnergy[b] = e[3] / count;
    }

    // Kick per bar, intro and outro.
    const double kickLevel = percentile(low, kKickPercentile) - kKickThresholdDb;
    map.kick.resize(n);
    for (int b = 0; b < n; b++) map.kick[b] = low[b] >= kickLevel && low[b] - full[b] >= kKickMinShareDb;
    int firstRun = -1, lastRunEnd = -1;
    for (int b = 0; b < n;) {
        if (!map.kick[b]) { b++; continue; }
        int e = b;
        while (e < n && map.kick[e]) e++;
        if (e - b >= kSteadyRunBars) {
            if (firstRun < 0) firstRun = b;
            lastRunEnd = e;
        }
        b = e;
    }
    if (firstRun >= 0) {
        map.introEndBar = firstRun;
        map.outroStartBar = lastRunEnd;
    }

    // Pauses and drops.
    std::vector<int> pauseBefore;  // no-kick bars before each drop's section
    // A silent intro must not give its drop a jump from the dB floor: the
    // level before a drop is at least the kDropFloorPercentile level of the
    // non-silent bars without kick (over all bars it would be a kick level
    // whenever pauses are rare, and every drop would measure ~0 dB).
    const double silence = percentile(full, kKickPercentile) - kSilenceGateDb;
    std::vector<double> quiet;
    for (int b = 0; b < n; b++)
        if (!map.kick[b] && full[b] >= silence) quiet.push_back(full[b]);
    const double beforeFloor = quiet.empty() ? silence : percentile(quiet, kDropFloorPercentile);
    auto addDrop = [&](int bar, int pause) {
        double after = 0, before = 0;
        int na = 0, nb = 0;
        for (int b = bar; b < std::min(n, bar + kDropStrengthBars); b++, na++) after += fullEnergy[b];
        for (int b = std::max(0, bar - kDropStrengthBars); b < bar; b++, nb++) before += fullEnergy[b];
        double beforeDb = std::max(beforeFloor, toDb(before / std::max(1, nb)));
        map.drops.push_back({bar, toDb(after / std::max(1, na)) - beforeDb});
        pauseBefore.push_back(pause);
    };
    for (int b = map.introEndBar; b < map.outroStartBar;) {
        if (map.kick[b]) { b++; continue; }
        int e = b;
        while (e < map.outroStartBar && !map.kick[e]) e++;
        map.pauses.push_back({b, e - b});
        b = e;
    }
    // Drop candidates by kick section: a section is a maximal stretch of kick
    // bars with no gap over kSectionMaxGapBars; it qualifies at
    // kSectionMinBars, or kSectionMinBarsAtOutro when it reaches the outro
    // start or the last bar. Its drop is the start of its first kick run of
    // kDropMinRunBars. A section that starts before kDropMinStartBar has no
    // drop (the track opens with the kick). The first qualifying section's
    // drop is the intro-end drop: never replaced. The first qualifying section
    // counts as first even when it gives no drop (no 4-bar run, or it starts
    // before kDropMinStartBar): later sections' drops are then not protected.
    int firstDrop = -1;
    bool firstSection = true;
    for (int s = 0, prevEnd = 0; s < n;) {
        if (!map.kick[s]) { s++; continue; }
        int e = s + 1;  // one past the section's last kick bar
        for (int b = e; b < n && b - e <= kSectionMaxGapBars; b++)
            if (map.kick[b]) e = b + 1;
        const int length = e - s;
        const bool qualifies = length >= kSectionMinBars ||
            (length >= kSectionMinBarsAtOutro && (e >= map.outroStartBar || e >= n));
        int drop = -1;
        for (int b = s; qualifies && drop < 0 && b < e;) {
            if (!map.kick[b]) { b++; continue; }
            int r = b;
            while (r < e && map.kick[r]) r++;
            if (r - b >= kDropMinRunBars) drop = b;
            b = r;
        }
        if (drop >= 0 && s >= kDropMinStartBar) {
            if (firstSection) firstDrop = drop;
            addDrop(drop, s - prevEnd);
        }
        if (qualifies) firstSection = false;
        prevEnd = e;
        s = e;
    }
    spaceDrops(&map.drops, &pauseBefore, firstDrop);
    map.biggestDrop = biggestDrop(map.drops, pauseBefore);

    // Texture changes: peaks of a Gaussian-tapered novelty curve over the
    // band levels and the balance between them (low - mid and low - high, so
    // "the mix opens up", mids and highs pulled back under a steady kick,
    // reads as a change). Only kick bars count: each feature is z-scored by
    // its mean and spread over the kick bars, and each side of the kernel
    // averages the kick bars only, so intros, breakdowns and 1-bar breaks
    // neither widen the spread (which would hide a 3-4 dB shift) nor read as
    // changes themselves. Without kick bars, every bar counts.
    std::vector<uint8_t> counts(map.kick);
    if (std::find(counts.begin(), counts.end(), 1) == counts.end()) counts.assign(n, 1);
    std::vector<std::vector<double>> feat = {low, mid, high, full, std::vector<double>(n), std::vector<double>(n)};
    for (int b = 0; b < n; b++) {
        feat[4][b] = low[b] - mid[b];
        feat[5][b] = low[b] - high[b];
    }
    for (auto &v : feat) {
        double mean = 0, var = 0, m = 0;
        for (int b = 0; b < n; b++)
            if (counts[b]) { mean += v[b]; m++; }
        mean /= m;
        for (int b = 0; b < n; b++)
            if (counts[b]) var += (v[b] - mean) * (v[b] - mean);
        double sd = std::max(kNoveltyMinStdDb, std::sqrt(var / m));
        for (double &d : v) d = (d - mean) / sd;
    }
    std::vector<double> novelty(n, 0.0);
    for (int b = 1; b < n; b++) {
        double dist = 0;
        for (const auto &v : feat) {
            double l = 0, lw = 0, r = 0, rw = 0;
            for (int k = 0; k < kNoveltyHalfWidthBars; k++) {
                double w = std::exp(-0.5 * (k + 0.5) * (k + 0.5) / (kNoveltySigmaBars * kNoveltySigmaBars));
                if (b - 1 - k >= 0 && counts[b - 1 - k]) { l += w * v[b - 1 - k]; lw += w; }
                if (b + k < n && counts[b + k]) { r += w * v[b + k]; rw += w; }
            }
            if (lw > 0 && rw > 0) {
                double d = r / rw - l / lw;
                dist += d * d;
            }
        }
        novelty[b] = std::sqrt(dist);
    }
    // Candidates are kick bars only (a no-kick bar straddles a pause, where
    // the kick bars either side of it differ anyway), and so is the
    // percentile threshold, which pause-straddling bars would inflate.
    std::vector<double> kickNovelty;
    for (int b = 1; b < n; b++)
        if (counts[b]) kickNovelty.push_back(novelty[b]);
    const double threshold = std::max(kTextureMinNovelty, percentile(kickNovelty, kNoveltyPercentile));
    std::vector<int> candidates;
    for (int b = 1; b < n; b++)
        if (counts[b] && novelty[b] > novelty[b - 1] && (b + 1 >= n || novelty[b] >= novelty[b + 1]) &&
            novelty[b] > threshold)
            candidates.push_back(b);
    std::stable_sort(candidates.begin(), candidates.end(), [&](int a, int b) { return novelty[a] > novelty[b]; });

    // Texture bars are checked at the phrase boundary the director snaps them
    // to, so the selection depends on the phrase offset, which in turn counts
    // the texture bars. Start from the drops alone and re-run until the two
    // agree (or kPhraseOffsetPasses runs out; the offset used for the last
    // selection is kept, so the director snaps with the same one).
    map.phraseOffset = phraseOffsetFor(map.drops, {});
    for (int pass = 0; pass < kPhraseOffsetPasses; pass++) {
        map.textureBars = selectTextureBars(candidates, map);
        const int offset = phraseOffsetFor(map.drops, map.textureBars);
        if (offset == map.phraseOffset) break;
        if (pass + 1 < kPhraseOffsetPasses) map.phraseOffset = offset;
    }

    int kickBars = 0;
    for (int b = map.introEndBar; b < map.outroStartBar; b++) kickBars += map.kick[b];
    map.steadyKick = n >= kMinBars && bt.confidence >= kMinConfidence && map.outroStartBar > map.introEndBar &&
                     2 * kickBars >= map.outroStartBar - map.introEndBar;
    return map;
}

} // namespace vj
