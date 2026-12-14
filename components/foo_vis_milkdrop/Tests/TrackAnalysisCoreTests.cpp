#include "TestHarness.h"
#include "SyntheticTrack.h"
#include "../src/Core/TrackAnalysisCore.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace {

const std::function<bool()> kNever = [] { return false; };

vj::TrackMap analyze(const std::vector<float> &audio, double sr) {
    return vj::analyzeTrack(audio.data(), audio.size(), sr, kNever);
}

// Largest distance between a detected bar start and the true downbeat of the
// same bar; 1e9 when the bar counts differ.
double worstBarError(const vj::TrackMap &map, const std::vector<double> &downbeats) {
    if (map.barStarts.size() != downbeats.size()) return 1e9;
    double worst = 0;
    for (size_t i = 0; i < downbeats.size(); i++)
        worst = std::max(worst, std::fabs(map.barStarts[i] - downbeats[i]));
    return worst;
}

bool hasPause(const vj::TrackMap &map, int startBar, int bars) {
    for (const vj::Pause &p : map.pauses)
        if (p.startBar == startBar && p.bars == bars) return true;
    return false;
}

std::vector<int> dropBars(const vj::TrackMap &map) {
    std::vector<int> bars;
    for (const vj::Drop &d : map.drops) bars.push_back(d.bar);
    return bars;
}

std::string join(const std::vector<int> &v) {
    std::string s;
    for (int x : v) s += (s.empty() ? "" : ",") + std::to_string(x);
    return s;
}

// Multiplies bars [fromBar, toBar) of the rendered audio by `gain`.
void scaleBars(std::vector<float> &audio, double sr, const std::vector<double> &downbeats, int fromBar, int toBar,
               float gain) {
    size_t first = (size_t)std::lround(downbeats[(size_t)fromBar] * sr);
    size_t last = toBar < (int)downbeats.size() ? (size_t)std::lround(downbeats[(size_t)toBar] * sr) : audio.size();
    for (size_t i = first; i < last && i < audio.size(); i++) audio[i] *= gain;
}

// Kick-off runs for a per-bar pattern: 'x' kick, anything else no kick.
std::vector<std::pair<int, int>> kickOffFrom(const std::string &pattern) {
    std::vector<std::pair<int, int>> off;
    for (int b = 0; b < (int)pattern.size();) {
        if (pattern[(size_t)b] == 'x') { b++; continue; }
        int e = b;
        while (e < (int)pattern.size() && pattern[(size_t)e] != 'x') e++;
        off.push_back({b, e - b});
        b = e;
    }
    return off;
}

vj::TrackMap analyzePattern(const std::string &pattern) {
    SynthSpec spec;
    spec.bars = (int)pattern.size();
    spec.kickOff = kickOffFrom(pattern);
    return analyze(synthesize(spec, nullptr), spec.sampleRate);
}

void structure() {
    g_context = "structure 175 BPM";
    SynthSpec spec;
    spec.bars = 200;
    spec.kickOff = {{0, 16}, {96, 4}, {180, 20}};
    std::vector<double> downbeats;
    std::vector<float> audio = synthesize(spec, &downbeats);
    vj::TrackMap map = analyze(audio, spec.sampleRate);
    double worst = worstBarError(map, downbeats);
    printf("  structure: bpm %.3f, bars %zu, intro %d, outro %d, drops {%s}, worst bar error %.1f ms\n", map.bpm,
           map.barStarts.size(), map.introEndBar, map.outroStartBar, join(dropBars(map)).c_str(), worst * 1000);
    CHECK_EQ(map.introEndBar, 16, "intro ends at bar 16");
    CHECK_EQ(map.outroStartBar, 180, "outro starts at bar 180");
    CHECK(hasPause(map, 96, 4), "pause {96, 4}");
    CHECK(dropBars(map) == std::vector<int>({16, 100}), "drops at 16 and 100");
    CHECK(map.steadyKick, "steady kick");
    CHECK(std::fabs(map.bpm - 175) < 1.0, "bpm");
    CHECK(std::fabs(map.durationSeconds - downbeats.back() - 4 * 60.0 / 175) < 0.01, "duration");
    CHECK_EQ(map.barStarts.size(), 200, "200 bars");
    CHECK(worst <= 0.040, "bar starts within 40 ms of the downbeats (22050 Hz)");
    CHECK(map.biggestDrop >= 0 && map.biggestDrop < (int)map.drops.size(), "biggest drop set");
    CHECK(map.phraseOffset >= 0 && map.phraseOffset < 8, "phrase offset in range");
    CHECK_EQ(map.kick.size(), map.barStarts.size(), "kick flag per bar");
    CHECK(map.kick.size() == 200 && map.kick[10] == 0 && map.kick[50] == 1 && map.kick[97] == 0 && map.kick[190] == 0,
          "kick flags");
    for (size_t i = 1; i < map.drops.size(); i++) CHECK(map.drops[i].bar > map.drops[i - 1].bar, "drops ascending");
}

// Factor 1 with non-finite samples takes the copying path, which treats them
// as 0: the map equals the one for the same audio with zeros there.
void nonFiniteAtFactorOne() {
    g_context = "NaN at 22050 Hz";
    SynthSpec spec;
    spec.bars = 64;
    spec.kickOff = {{0, 8}, {40, 4}, {56, 8}};
    std::vector<float> clean = synthesize(spec, nullptr);
    std::vector<float> dirty = clean;
    for (size_t i : {(size_t)100, clean.size() / 3, clean.size() / 2 + 7}) {
        clean[i] = 0.0f;
        dirty[i] = NAN;
    }
    dirty[clean.size() / 4] = INFINITY;
    clean[clean.size() / 4] = 0.0f;
    vj::TrackMap a = analyze(clean, spec.sampleRate), b = analyze(dirty, spec.sampleRate);
    CHECK(a.steadyKick && b.steadyKick, "steady kick with NaN in the input");
    CHECK(a.barStarts == b.barStarts && a.bpm == b.bpm, "same grid as zeros");
    CHECK(dropBars(a) == dropBars(b) && a.introEndBar == b.introEndBar && a.outroStartBar == b.outroStartBar,
          "same structure as zeros");
}

void decimation() {
    g_context = "decimation 44100 Hz";
    SynthSpec spec;
    spec.sampleRate = 44100;
    spec.bpmStart = spec.bpmEnd = 160;
    spec.bars = 64;
    spec.kickOff = {{0, 8}, {40, 4}, {56, 8}};
    std::vector<double> downbeats;
    std::vector<float> audio = synthesize(spec, &downbeats);
    vj::TrackMap map = analyze(audio, spec.sampleRate);
    double worst = worstBarError(map, downbeats);
    printf("  44100 Hz: bpm %.3f, bars %zu, intro %d, outro %d, worst bar error %.1f ms\n", map.bpm,
           map.barStarts.size(), map.introEndBar, map.outroStartBar, worst * 1000);
    CHECK_EQ(map.barStarts.size(), 64, "64 bars");
    CHECK(worst <= 0.040, "bar starts within 40 ms of the downbeats (44100 Hz)");
    CHECK_EQ(map.introEndBar, 8, "intro");
    CHECK_EQ(map.outroStartBar, 56, "outro");
    CHECK(dropBars(map) == std::vector<int>({8, 44}), "drops");
    CHECK(map.steadyKick, "steady kick");
}

void oneBarGaps() {
    g_context = "7 on, 1 off";
    SynthSpec spec;
    spec.bars = 160;
    for (int bar = 7; bar < spec.bars; bar += 8) spec.kickOff.push_back({bar, 1});
    std::vector<double> downbeats;
    std::vector<float> audio = synthesize(spec, &downbeats);
    vj::TrackMap map = analyze(audio, spec.sampleRate);
    printf("  7 on 1 off: intro %d, outro %d, pauses %zu, drops {%s}, worst bar error %.1f ms\n", map.introEndBar,
           map.outroStartBar, map.pauses.size(), join(dropBars(map)).c_str(), worstBarError(map, downbeats) * 1000);
    bool onlyIntro = map.drops.empty() || (map.drops.size() == 1 && map.drops[0].bar == map.introEndBar);
    CHECK(onlyIntro, "only the intro-end drop, if any");
    for (const vj::Drop &d : map.drops) CHECK(d.bar % 8 != 0 || d.bar == map.introEndBar, "no drop after a 1-bar gap");
    CHECK(!map.pauses.empty(), "1-bar pauses recorded");
    for (const vj::Pause &p : map.pauses) CHECK_EQ(p.bars, 1, "pauses are 1 bar");
    CHECK(hasPause(map, 15, 1) && hasPause(map, 79, 1) && hasPause(map, 151, 1), "pauses at the gaps");
    CHECK(map.steadyKick, "steady kick");
}

// Kick returning for only 1-3 bars after 2-4 bar gaps, repeatedly (bars
// 40-80), between steady sections: no drop in the choppy section.
void choppy() {
    g_context = "choppy";
    SynthSpec spec;
    spec.bars = 128;
    spec.kickOff = {{0, 16}};
    const int gaps[] = {2, 3, 4, 2, 3, 4, 2, 3};
    const int runs[] = {1, 2, 3, 1, 3, 2, 1, 2};
    int bar = 40, lastReturn = 40;
    for (int i = 0; i < 8; i++) {
        spec.kickOff.push_back({bar, gaps[i]});
        lastReturn = bar + gaps[i];   // after the last gap the kick stays: a real drop
        bar += gaps[i] + runs[i];
    }
    std::vector<double> downbeats;
    std::vector<float> audio = synthesize(spec, &downbeats);
    vj::TrackMap map = analyze(audio, spec.sampleRate);
    printf("  choppy: intro %d, pauses %zu, drops {%s}, kick stays from %d\n", map.introEndBar, map.pauses.size(),
           join(dropBars(map)).c_str(), lastReturn);
    CHECK_EQ(map.introEndBar, 16, "intro ends at bar 16");
    for (const vj::Drop &d : map.drops)
        CHECK(d.bar < 40 || d.bar >= lastReturn, "no drop while the kick keeps dropping out");
    CHECK(hasPause(map, 40, 2) && hasPause(map, 43, 3), "the gaps are still reported as pauses");
    CHECK(map.biggestDrop < (int)map.drops.size(), "biggest drop in range");
}

// Tekno: 7 bars on, 1 off, with real 4-bar pauses every 32 bars. The drops
// after the 4-bar pauses are followed by 7-bar runs and are kept.
void teknoDrops() {
    g_context = "tekno 7 on 1 off with 4-bar pauses";
    SynthSpec spec;
    spec.bars = 160;
    spec.kickOff = {{0, 8}};
    for (int bar = 15; bar < 150; bar += 8) {
        if ((bar + 1) % 32 == 0) spec.kickOff.push_back({bar - 3, 4});   // a 4-bar pause ending at bar+1
        else spec.kickOff.push_back({bar, 1});
    }
    std::vector<double> downbeats;
    std::vector<float> audio = synthesize(spec, &downbeats);
    vj::TrackMap map = analyze(audio, spec.sampleRate);
    printf("  tekno: intro %d, outro %d, drops {%s}\n", map.introEndBar, map.outroStartBar,
           join(dropBars(map)).c_str());
    CHECK(dropBars(map) == std::vector<int>({8, 32, 64, 96, 128}), "one drop per section start");
    for (const vj::Drop &d : map.drops) CHECK(d.bar == 8 || d.bar % 32 == 0, "none after a 1-bar gap");
    CHECK(hasPause(map, 28, 4) && hasPause(map, 39, 1), "4-bar and 1-bar pauses reported");
}

// Spacing: two qualifying drops 10 bars apart keep the first unless the
// second is kDropReplaceDb stronger.
// Constellar's tease: kick runs of 2-5 bars between 2-4-bar gaps for 64
// bars, then a gap, a lone kick, a 1-bar gap and a 32-bar run. Only the
// 32-bar run is a drop.
void teaseThenDrop() {
    g_context = "tease, then the drop";
    std::string p(8, '.');
    const int runs[] = {2, 5, 3, 4, 2, 5, 3, 4, 2, 5, 3, 2};
    const int gaps[] = {3, 2, 4, 2, 3, 4, 2, 3, 4, 2, 3, 2};
    for (int i = 0; p.size() < 72; i++) {
        p += std::string((size_t)runs[i % 12], 'x');
        p += std::string((size_t)gaps[i % 12], '.');
    }
    p.resize(72, '.');
    p += "..x.";
    const int dropBar = (int)p.size();
    p += std::string(32, 'x') + std::string(8, '.');
    vj::TrackMap map = analyzePattern(p);
    printf("  tease: intro %d, outro %d, drops {%s}, run from %d\n", map.introEndBar, map.outroStartBar,
           join(dropBars(map)).c_str(), dropBar);
    CHECK(dropBars(map) == std::vector<int>({dropBar}), "one drop, at the start of the 32-bar run");
    CHECK(map.biggestDrop == 0, "it is the biggest drop");
}

// A 5-bar return followed by an 8-bar gap inside a steady track is no drop;
// the return after the 8-bar gap is.
void shortReturn() {
    g_context = "short return";
    std::string p = std::string(16, '.') + std::string(44, 'x') + ".." + std::string(5, 'x') + std::string(8, '.') +
                    std::string(45, 'x') + std::string(8, '.');
    vj::TrackMap map = analyzePattern(p);
    printf("  short return: drops {%s}\n", join(dropBars(map)).c_str());
    CHECK(dropBars(map) == std::vector<int>({16, 75}), "no drop at the 5-bar return (bar 62)");
}

// A 10-bar section mid-track is too short; a 10-bar section that runs into
// the outro is a drop.
void shortSections() {
    g_context = "short sections";
    std::string p = std::string(16, '.') + std::string(44, 'x') + "...." + std::string(10, 'x') + "...." +
                    std::string(32, 'x') + ".." + std::string(10, 'x') + std::string(6, '.');
    vj::TrackMap map = analyzePattern(p);
    printf("  short sections: outro %d, drops {%s}\n", map.outroStartBar, join(dropBars(map)).c_str());
    CHECK_EQ(map.outroStartBar, 122, "outro after the last section");
    CHECK(dropBars(map) == std::vector<int>({16, 78, 112}), "none at the mid-track 10 bars (64), one at the outro's (112)");
}

// Section lengths at the outro: exactly kSectionMinBarsAtOutro bars is a
// drop, one bar fewer is not. A qualifying section whose first 4-bar run
// follows a 1-bar gap has its drop at that run.
void sectionEdges() {
    g_context = "section edges";
    const std::string head = std::string(16, '.') + std::string(40, 'x') + "....";
    vj::TrackMap eight = analyzePattern(head + std::string(8, 'x') + std::string(8, '.'));
    printf("  8 bars into the outro: outro %d, drops {%s}\n", eight.outroStartBar, join(dropBars(eight)).c_str());
    CHECK(dropBars(eight) == std::vector<int>({16, 60}), "8 bars reaching the outro: a drop");
    vj::TrackMap seven = analyzePattern(head + "xxxx.xx" + std::string(8, '.'));
    printf("  7 bars into the outro: outro %d, drops {%s}\n", seven.outroStartBar, join(dropBars(seven)).c_str());
    CHECK_EQ(seven.outroStartBar, 64, "the outro starts after the last 4-bar run");
    CHECK(dropBars(seven) == std::vector<int>({16}), "7 bars reaching the outro: none");
    vj::TrackMap late = analyzePattern(head + "xx.x.xxx." + std::string(20, 'x') + std::string(8, '.'));
    printf("  late run: drops {%s}\n", join(dropBars(late)).c_str());
    CHECK(dropBars(late) == std::vector<int>({16, 69}), "the drop is at the first 4-bar run, after a 1-bar gap");
}

void dropSpacing() {
    g_context = "drop spacing";
    using vj::analysis_detail::spaceDrops;
    std::vector<vj::Drop> drops = {{20, 6.0}, {30, 8.0}};
    std::vector<int> pauses = {2, 2};
    spaceDrops(&drops, &pauses, -1);
    CHECK(drops.size() == 1 && drops[0].bar == 20, "2 dB stronger 10 bars later: the first stays");
    drops = {{20, 6.0}, {30, 9.0}};
    pauses = {2, 4};
    spaceDrops(&drops, &pauses, -1);
    CHECK(drops.size() == 1 && drops[0].bar == 30 && pauses[0] == 4, "3 dB stronger: the second replaces it");
    drops = {{20, 6.0}, {36, 5.0}, {40, 4.0}};
    pauses = {2, 2, 3};
    spaceDrops(&drops, &pauses, -1);
    CHECK(drops.size() == 2 && drops[0].bar == 20 && drops[1].bar == 36 && pauses.size() == 2,
          "16 bars apart are both kept; spacing is from the last kept drop");
    drops = {{20, 6.0}, {28, 9.5}, {34, 9.0}};
    pauses = {2, 2, 2};
    spaceDrops(&drops, &pauses, -1);
    CHECK(drops.size() == 1 && drops[0].bar == 28, "a replacement resets the spacing");
    // The intro-end drop is never replaced or discarded; a stronger drop close after it is discarded.
    drops = {{16, 5.0}, {22, 9.0}, {40, 6.0}};
    pauses = {16, 2, 2};
    spaceDrops(&drops, &pauses, 16);
    CHECK(drops.size() == 2 && drops[0].bar == 16 && drops[1].bar == 40 && pauses[0] == 16,
          "the intro-end drop stays; 4 dB stronger 6 bars later is discarded");
    drops = {{22, 9.0}, {30, 5.0}};
    pauses = {2, 2};
    spaceDrops(&drops, &pauses, 16);
    CHECK(drops.size() == 1 && drops[0].bar == 22, "no intro-end drop: the rule as usual");

    // End to end: a section 42-57 whose first 4-bar run starts at 50 (drop
    // 50, measured against a kick bar and a gap bar, so weak), then a 2-bar gap
    // and a section from 60 (drop 60, 10 bars later, measured against the gap).
    for (float gain : {1.0f, 16.0f}) {
        SynthSpec spec;
        spec.bars = 96;
        spec.kickOff = kickOffFrom(std::string(16, '.') + std::string(24, 'x') + "..x.xxx.x." + std::string(8, 'x') +
                                   ".." + std::string(36, 'x'));
        std::vector<double> downbeats;
        std::vector<float> audio = synthesize(spec, &downbeats);
        scaleBars(audio, spec.sampleRate, downbeats, 50, 54, gain);
        vj::TrackMap map = analyze(audio, spec.sampleRate);
        printf("  spacing (gain %.0f on bar 50): drops", gain);
        for (const vj::Drop &d : map.drops) printf(" %d (%.1f dB)", d.bar, d.strength);
        printf("\n");
        if (gain == 1.0f) CHECK(dropBars(map) == std::vector<int>({16, 60}), "3+ dB stronger 10 bars later: it replaces the first");
        else CHECK(dropBars(map) == std::vector<int>({16, 50}), "first played 24 dB louder: it stays");
    }
}

void texture() {
    g_context = "texture";
    SynthSpec spec;
    spec.bars = 160;
    spec.hatsDenseFromBar = 64;
    std::vector<double> downbeats;
    std::vector<float> audio = synthesize(spec, &downbeats);
    vj::TrackMap map = analyze(audio, spec.sampleRate);
    printf("  texture: texture bars {%s}\n", join(map.textureBars).c_str());
    bool near64 = false;
    for (int b : map.textureBars) near64 = near64 || std::abs(b - 64) <= 2;
    CHECK(near64, "a texture bar within 2 of bar 64");
    CHECK(std::is_sorted(map.textureBars.begin(), map.textureBars.end()), "texture bars ascending");
}

// "The mix opens up": from bar 64 the hats (all of the mid and high bands)
// play 4 dB quieter while kick and bass stay, so only the balance between
// the low band and the mid/high bands shifts. A quiet intro (bars 0-15, 30 dB
// down) and a 1-bar kick break every 16 bars widen the spread of the band
// levels over the whole track, as real intros and breakdowns do. The same
// track without the shift has no texture change at all.
void textureBalance() {
    g_context = "texture balance";
    SynthSpec spec;
    spec.bars = 160;
    for (int b = 27; b < 150; b += 16) spec.kickOff.push_back({b, 1});
    std::vector<double> downbeats;
    const std::vector<float> full = synthesize(spec, &downbeats);
    SynthSpec hatsOnly = spec;
    hatsOnly.kick = false;
    const std::vector<float> hats = synthesize(hatsOnly, nullptr);  // same seed: the same hats
    const size_t from = (size_t)std::lround(downbeats[64] * spec.sampleRate);
    const float gain = (float)std::pow(10.0, -4.0 / 20.0);
    std::vector<float> audio = full;
    for (size_t i = from; i < audio.size() && i < hats.size(); i++) audio[i] = full[i] - hats[i] + gain * hats[i];
    std::vector<float> steadyAudio = full;
    scaleBars(audio, spec.sampleRate, downbeats, 0, 16, 0.03f);
    scaleBars(steadyAudio, spec.sampleRate, downbeats, 0, 16, 0.03f);
    vj::TrackMap map = analyze(audio, spec.sampleRate);
    printf("  texture balance: texture bars {%s}\n", join(map.textureBars).c_str());
    bool near64 = false;
    for (int b : map.textureBars) near64 = near64 || std::abs(b - 64) <= 4;
    CHECK(near64, "mids and highs 4 dB down at bar 64: a texture bar within 4 of bar 64");

    vj::TrackMap steady = analyze(steadyAudio, spec.sampleRate);
    printf("  texture balance: steady track texture bars {%s}\n", join(steady.textureBars).c_str());
    CHECK(steady.textureBars.empty(), "a steady track has no texture change");
}

// The hats (mid and high bands) play 4 dB quieter from `shiftBar`, with
// kick and bass unchanged.
std::vector<float> hatsShiftTrack(const SynthSpec &spec, int shiftBar) {
    std::vector<double> downbeats;
    const std::vector<float> full = synthesize(spec, &downbeats);
    SynthSpec hatsOnly = spec;
    hatsOnly.kick = false;
    const std::vector<float> hats = synthesize(hatsOnly, nullptr);
    const size_t from = (size_t)std::lround(downbeats[(size_t)shiftBar] * spec.sampleRate);
    const float gain = (float)std::pow(10.0, -4.0 / 20.0);
    std::vector<float> audio = full;
    for (size_t i = from; i < audio.size() && i < hats.size(); i++) audio[i] = full[i] - hats[i] + gain * hats[i];
    return audio;
}

// A texture change must land on a kick bar, clear of the bars before a drop.
void textureClearOfDrops() {
    g_context = "texture clear of drops";
    // A 10-bar breakdown (60-69) with the shift in its middle (bar 64), then
    // 8 kick bars too short for a drop, a 4-bar pause and the drop at 82.
    // The novelty peaks inside the breakdown: no texture bar there.
    SynthSpec spec;
    spec.bars = 160;
    spec.kickOff = {{60, 10}, {78, 4}};
    vj::TrackMap map = analyze(hatsShiftTrack(spec, 64), spec.sampleRate);
    printf("  breakdown shift: drops {%s}, texture bars {%s}\n", join(dropBars(map)).c_str(),
           join(map.textureBars).c_str());
    bool inBreakdown = false;
    for (int b : map.textureBars) inBreakdown = inBreakdown || (b >= 60 && b < 70);
    CHECK(!inBreakdown, "no texture bar on the no-kick bars of a breakdown");

    // The shift at bar 78, 5 bars before the drop at 83 (pause 81-82).
    spec.kickOff = {{81, 2}};
    map = analyze(hatsShiftTrack(spec, 78), spec.sampleRate);
    printf("  shift before a drop: drops {%s}, texture bars {%s}\n", join(dropBars(map)).c_str(),
           join(map.textureBars).c_str());
    CHECK(dropBars(map) == std::vector<int>({83}), "the drop at 83");
    bool beforeDrop = false;
    for (int b : map.textureBars) {
        const int s = vj::textureSnapBar(b, map.phraseOffset);
        beforeDrop = beforeDrop || (s <= 83 && 83 - s < vj::kTextureDropShadowBeforeBars);
    }
    CHECK(!beforeDrop, "no texture bar snapping within kTextureDropShadowBeforeBars before a drop");
}

// Texture bars are judged at the boundary the director snaps them to.
void textureSnapShadow() {
    g_context = "texture snap shadow";
    CHECK(vj::textureSnapBar(77, 0) == 80 && vj::textureSnapBar(76, 0) == 80 && vj::textureSnapBar(75, 0) == 72,
          "snap: nearest boundary, ties to the later");
    CHECK(vj::textureSnapBar(66, 3) == 67 && vj::textureSnapBar(71, 3) == 75 && vj::textureSnapBar(2, 7) == -1,
          "snap with a phrase offset");
    // Same grid the director plays: mirror of the director's rule.
    bool agree = true;
    for (int off = 0; off < 8; off++)
        for (int t = -20; t < 200; t++) {
            const int s = vj::textureSnapBar(t, off);
            agree = agree && ((s - off) % 8 + 8) % 8 == 0 && s - t <= 4 && t - s < 4;
        }
    CHECK(agree, "snap lands on the grid, at most 4 later or 3 earlier");

    vj::TrackMap map;
    map.introEndBar = 0;
    map.outroStartBar = 200;
    map.phraseOffset = 0;
    map.drops = {{87, 6.0}};
    CHECK(vj::selectTextureBars({77}, map).empty(), "77 snaps to 80, 7 bars before the drop at 87: no texture");
    CHECK(vj::selectTextureBars({77, 66}, map) == std::vector<int>({66}),
          "a stronger dead candidate no longer suppresses a weaker live one within 16 bars");
    CHECK(vj::selectTextureBars({90}, map).empty(), "90 snaps to 88, 1 bar after the drop: no texture");
    CHECK(vj::selectTextureBars({100}, map) == std::vector<int>({100}), "100 snaps to 104, 17 bars after: kept");
    CHECK(vj::selectTextureBars({100, 92}, map) == std::vector<int>({100}), "spacing among survivors still applies");
    map.phraseOffset = 7;  // 77 snaps to 79, 8 bars before 87: clear
    CHECK(vj::selectTextureBars({77}, map) == std::vector<int>({77}), "snapped 8 bars before a drop: kept");
}

// Pauses of 2 bars (24-25) and 8 bars (72-79); the bars after `louderBar` are
// played 6 dB louder.
vj::TrackMap dropTrack(int louderBar) {
    SynthSpec spec;
    spec.bars = 96;
    spec.kickOff = {{24, 2}, {72, 8}};
    std::vector<double> downbeats;
    std::vector<float> audio = synthesize(spec, &downbeats);
    scaleBars(audio, spec.sampleRate, downbeats, louderBar, louderBar + 4, 2.0f);
    return analyze(audio, spec.sampleRate);
}

void dropStrength() {
    g_context = "drop strength";
    vj::TrackMap loud8 = dropTrack(80);
    CHECK(dropBars(loud8) == std::vector<int>({26, 80}), "drops after both pauses");
    if (loud8.drops.size() == 2) {
        printf("  drop strength, 8-bar pause louder: %.1f dB / %.1f dB\n", loud8.drops[0].strength,
               loud8.drops[1].strength);
        CHECK(loud8.biggestDrop == 1, "biggest drop is the louder return after 8 bars");
        CHECK(std::fabs(loud8.drops[1].strength - loud8.drops[0].strength - 6.0) < 1.5, "6 dB stronger");
    }
    vj::TrackMap loud2 = dropTrack(26);
    CHECK(dropBars(loud2) == std::vector<int>({26, 80}), "drops after both pauses");
    if (loud2.drops.size() == 2) {
        printf("  drop strength, 2-bar pause louder: %.1f dB / %.1f dB\n", loud2.drops[0].strength,
               loud2.drops[1].strength);
        CHECK(loud2.biggestDrop == 0, "loudness outranks pause length");
    }
}

// A 50 Hz boom like the kick, added at `at` seconds.
void addBoom(std::vector<float> &audio, double sr, double at) {
    for (size_t i = (size_t)(at * sr); i < audio.size() && i < (size_t)((at + 0.3) * sr); i++) {
        double t = (double)i / sr - at;
        audio[i] += (float)(std::sin(2 * 3.14159265358979323846 * 50 * t) * std::exp(-t / 0.09));
    }
}

void offGridBoom() {
    const double period = 60.0 / 175;
    for (double off : {0.3, 0.5}) {
        g_context = "boom " + std::to_string(off) + " beat off the grid in a pause";
        SynthSpec spec;
        spec.bars = 64;
        spec.kickOff = {{24, 4}};
        std::vector<double> downbeats;
        std::vector<float> audio = synthesize(spec, &downbeats);
        addBoom(audio, spec.sampleRate, downbeats[25] + (1 + off) * period);
        vj::TrackMap map = analyze(audio, spec.sampleRate);
        double worst = worstBarError(map, downbeats);
        printf("  boom %.1f beat off-grid: worst bar error %.1f ms, drops {%s}\n", off, worst * 1000,
               join(dropBars(map)).c_str());
        CHECK(worst <= 0.040, "a lone boom does not bend the bar grid");
        CHECK(dropBars(map) == std::vector<int>({28}), "the drop after the pause");
    }
}

void leadIn() {
    const double period = 60.0 / 175;
    for (double lead : {0.6, 0.8}) {
        g_context = "lead-in of " + std::to_string(lead) + " beat";
        SynthSpec spec;
        spec.bars = 64;
        std::vector<double> downbeats;
        std::vector<float> audio = synthesize(spec, &downbeats);
        size_t pad = (size_t)(lead * period * spec.sampleRate);
        audio.insert(audio.begin(), pad, 0.0f);
        for (double &d : downbeats) d += (double)pad / spec.sampleRate;
        vj::TrackMap map = analyze(audio, spec.sampleRate);
        double worst = worstBarError(map, downbeats);
        printf("  %.1f beat lead-in: bars %zu, first bar %.3f s (true %.3f), worst bar error %.1f ms\n", lead,
               map.barStarts.size(), map.barStarts.empty() ? -1.0 : map.barStarts[0], downbeats[0], worst * 1000);
        CHECK_EQ(map.barStarts.size(), 64, "no phantom bar in the silence before the music");
        CHECK(worst <= 0.040, "bar starts on the downbeats");
    }
}

void silentIntroDrop() {
    g_context = "silent intro";
    SynthSpec spec;
    spec.bpmStart = spec.bpmEnd = 205;
    spec.bars = 180;
    spec.kickOff = {{0, 16}, {100, 4}};
    std::vector<double> downbeats;
    std::vector<float> audio = synthesize(spec, &downbeats);
    scaleBars(audio, spec.sampleRate, downbeats, 0, 16, 0.0f);    // silence, not hats
    scaleBars(audio, spec.sampleRate, downbeats, 104, 108, 2.0f); // the mid-track return is 6 dB louder
    vj::TrackMap map = analyze(audio, spec.sampleRate);
    printf("  silent intro: drops");
    for (const vj::Drop &d : map.drops) printf(" %d (%.1f dB)", d.bar, d.strength);
    printf(", biggest %d\n", map.biggestDrop);
    CHECK(dropBars(map) == std::vector<int>({16, 104}), "drops at the intro end and after the pause");
    CHECK(map.biggestDrop == 1, "the louder mid-track return is the biggest drop");
    CHECK(!map.drops.empty() && map.drops[0].strength < 60, "the intro drop is not measured from the dB floor");
}

void biggestDropChoice() {
    g_context = "biggest drop choice";
    using vj::analysis_detail::biggestDrop;
    // The tie band is measured from the strongest drop, so it does not chain.
    CHECK_EQ(biggestDrop({{10, 11.0}, {20, 10.6}, {30, 10.2}}, {2, 4, 8}), 1, "within 0.5 dB of the strongest");
    CHECK_EQ(biggestDrop({{10, 11.0}, {20, 10.6}, {30, 10.55}}, {2, 4, 8}), 2, "longest pause among the tied");
    CHECK_EQ(biggestDrop({{10, 12.0}, {20, 10.0}}, {2, 8}), 0, "strength outranks pause length");
    CHECK_EQ(biggestDrop({{10, 5.0}, {20, 5.0}}, {4, 4}), 0, "full tie: the earliest");
    CHECK_EQ(biggestDrop({}, {}), -1, "no drops");
}

void notSteady() {
    g_context = "review focus 1";
    {
        SynthSpec spec;
        spec.bars = 30;
        spec.seconds = 40;
        std::vector<float> audio = synthesize(spec, nullptr);
        vj::TrackMap map = analyze(audio, spec.sampleRate);
        printf("  40 s interlude: bars %zu, steady %d\n", map.barStarts.size(), (int)map.steadyKick);
        CHECK(!map.steadyKick, "40 s interlude is not steady");
    }
    {
        const double sr = 22050;
        std::vector<float> sine((size_t)(60 * sr));
        for (size_t i = 0; i < sine.size(); i++) sine[i] = (float)(0.5 * std::sin(2 * 3.14159265358979323846 * 220 * i / sr));
        vj::TrackMap map = analyze(sine, sr);
        CHECK(!map.steadyKick, "220 Hz sine is not steady");
        CHECK(std::fabs(map.durationSeconds - 60) < 0.01, "sine duration");
    }
    {
        std::vector<float> silence((size_t)(10 * 22050), 0.0f);
        vj::TrackMap map = analyze(silence, 22050);
        CHECK(!map.steadyKick, "silence is not steady");
    }
    {
        SynthSpec spec;
        spec.bars = 64;
        spec.kick = false;
        std::vector<float> audio = synthesize(spec, nullptr);
        vj::TrackMap map = analyze(audio, spec.sampleRate);
        CHECK(!map.steadyKick, "hats only is not steady");
    }
    CHECK(!vj::analyzeTrack(nullptr, 0, 22050, kNever).steadyKick, "no audio");
    std::vector<float> some(22050, 0.1f);
    CHECK(!vj::analyzeTrack(some.data(), some.size(), 0, kNever).steadyKick, "zero sample rate");
    CHECK(!vj::analyzeTrack(some.data(), some.size(), NAN, kNever).steadyKick, "NaN sample rate");
    CHECK(!vj::analyzeTrack(some.data(), some.size(), 1000, kNever).steadyKick, "very low sample rate");
}

void aborted() {
    g_context = "aborted";
    SynthSpec spec;
    spec.bars = 48;
    std::vector<float> audio = synthesize(spec, nullptr);
    vj::TrackMap now = vj::analyzeTrack(audio.data(), audio.size(), spec.sampleRate, [] { return true; });
    CHECK(!now.steadyKick && now.barStarts.empty(), "aborted from the start");
    int calls = 0;
    vj::TrackMap later = vj::analyzeTrack(audio.data(), audio.size(), spec.sampleRate, [&] { return ++calls > 3; });
    CHECK(!later.steadyKick && later.barStarts.empty() && later.drops.empty(), "aborted part-way");
    CHECK(calls > 3, "predicate polled during the analysis");
    vj::TrackMap full = vj::analyzeTrack(audio.data(), audio.size(), spec.sampleRate, kNever);
    CHECK(full.steadyKick && full.barStarts.size() == 48, "the same track unaborted");
}

void barLookup() {
    g_context = "barAt / barStart";
    vj::TrackMap map;
    for (int b = 0; b < 10; b++) map.barStarts.push_back(1.0 + 0.5 * b);
    CHECK_EQ(map.barAt(0.5), -1, "before the first bar");
    CHECK_EQ(map.barAt(1.0), 0, "first bar start");
    CHECK_EQ(map.barAt(3.6), 5, "inside bar 5");
    CHECK_EQ(map.barAt(3.5), 5, "bar 5 start");
    CHECK_EQ(map.barAt(100), 9, "past the end: last bar");
    CHECK(std::fabs(map.barStart(5) - 3.5) < 1e-9, "barStart inside");
    CHECK(std::fabs(map.barStart((int)map.barStarts.size() + 2) - 7.0) < 1e-9, "extrapolated past the end");
    CHECK(std::fabs(map.barStart(-2) - 0.0) < 1e-9, "extrapolated before the start");
    vj::TrackMap empty;
    CHECK_EQ(empty.barAt(1.0), -1, "empty map");
    CHECK(empty.barStart(3) == 0, "empty map start");
    vj::TrackMap one;
    one.barStarts = {2.0};
    CHECK_EQ(one.barAt(5), 0, "one bar");
    CHECK(std::isfinite(one.barStart(3)), "one bar extrapolation finite");
}

} // namespace

int main() {
    g_context = "constants";
    CHECK(vj::kInternalRate == 22050 && vj::kFftSize == 2048 && vj::kHop == 512, "analysis frame");
    CHECK(vj::kKickThresholdDb == 6 && vj::kSteadyRunBars == 4 && vj::kDropMinStartBar == 2, "rules");
    CHECK(vj::kDropMinRunBars == 4 && vj::kDropMinSpacingBars == 16 && vj::kDropReplaceDb == 3, "drop filters");
    CHECK(vj::kSectionMaxGapBars == 1 && vj::kSectionMinBars == 16 && vj::kSectionMinBarsAtOutro == 8, "sections");
    CHECK(vj::kMinBars == 32 && vj::kMinConfidence == 0.1, "steady thresholds");

    barLookup();
    aborted();
    notSteady();
    structure();
    decimation();
    nonFiniteAtFactorOne();
    oneBarGaps();
    choppy();
    teknoDrops();
    teaseThenDrop();
    shortReturn();
    shortSections();
    sectionEdges();
    dropSpacing();
    texture();
    textureBalance();
    textureClearOfDrops();
    textureSnapShadow();
    dropStrength();
    offGridBoom();
    leadIn();
    silentIntroDrop();
    biggestDropChoice();

    TEST_MAIN_END();
}
