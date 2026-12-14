#include "TestHarness.h"
#include "../src/Core/VJDirectorCore.h"

#include <cmath>
#include <cstdlib>
#include <fstream>
#include <string>
#include <vector>

namespace {

constexpr double kBar = 1.4;      // seconds per bar in the hand-built maps
constexpr double kFrame = 1.0 / 60;
constexpr double kLead = 0.1;     // hard-cut lead used by the sweeps

// 200 bars of exactly 1.4 s, phrase offset 0, intro 0-15, outro from 180,
// drops at 16 and 100 (100 biggest), a 4-bar pause 96-99, textures 41 and 130.
vj::TrackMap testMap(bool textures = true, bool drops = true) {
    vj::TrackMap m;
    const int n = 200;
    m.durationSeconds = n * kBar;
    m.bpm = vj::kBeatsPerBar * 60.0 / kBar;
    for (int b = 0; b < n; b++) m.barStarts.push_back(b * kBar);
    m.phraseOffset = 0;
    m.kick.assign(n, 0);
    for (int b = 16; b < 180; b++) m.kick[b] = !(b >= 96 && b < 100);
    m.introEndBar = 16;
    m.outroStartBar = 180;
    m.pauses = {{96, 4}};
    if (drops) {
        m.drops = {{16, 6.0}, {100, 9.0}};
        m.biggestDrop = 1;
    }
    if (textures) m.textureBars = {41, 130};
    m.steadyKick = true;
    return m;
}

struct Event {
    double position;
    vj::Decision d;
};

// Steps the director at 1/60 s from frame `from` up to (excluding) frame `to`,
// collecting every non-None decision.
std::vector<Event> sweep(vj::Director &dir, long from, long to, double lead = kLead) {
    std::vector<Event> out;
    for (long i = from; i < to; i++) {
        double p = i * kFrame;
        vj::Decision d = dir.update(p, lead);
        if (d.action != vj::Action::None) out.push_back({p, d});
    }
    return out;
}

// The first frame whose position is at or after `seconds`.
long frameOf(double seconds) {
    long i = (long)std::floor(seconds / kFrame);
    while (i * kFrame < seconds) i++;
    while (i > 0 && (i - 1) * kFrame >= seconds) i--;
    return i;
}
long endFrame() { return frameOf(200 * kBar) + 60; }

const Event *firstWith(const std::vector<Event> &ev, vj::Reason r) {
    for (const Event &e : ev)
        if (e.d.reason == r) return &e;
    return nullptr;
}

void trackStart() {
    g_context = "track start";
    vj::Director dir(testMap(), {}, true, 0);
    vj::Decision d = dir.update(0, kLead);
    CHECK(d.action == vj::Action::Blend, "first decision blends");
    CHECK(d.reason == vj::Reason::TrackStart, "reason track start");
    CHECK(d.newFamily && d.longBlend, "new family, long blend");
    CHECK_EQ(d.bar, 0, "bar");

    vj::Director quiet(testMap(), {}, false, 0);
    CHECK(quiet.update(0, kLead).action == vj::Action::None, "no track start when not announced");
    CHECK(quiet.update(kFrame, kLead).action == vj::Action::None, "nothing on the next frame either");
}

void hardCuts() {
    g_context = "hard cuts";
    vj::Director dir(testMap(), {}, true, 0);
    std::vector<Event> ev = sweep(dir, 0, endFrame());
    std::vector<Event> cuts;
    for (const Event &e : ev)
        if (e.d.action == vj::Action::HardCut) cuts.push_back(e);
    CHECK_EQ(cuts.size(), 2, "two cuts");
    if (cuts.size() != 2) return;
    CHECK(cuts[0].d.reason == vj::Reason::Drop && cuts[0].d.bar == 16, "bar 16 is a drop");
    CHECK(!cuts[0].d.newFamily, "intro-end drop keeps the family after a track start");
    CHECK(cuts[1].d.reason == vj::Reason::BiggestDrop && cuts[1].d.bar == 100, "bar 100 is the biggest drop");
    CHECK(!cuts[1].d.newFamily, "later drop keeps the family");
    const double cutAt = 100 * kBar - kLead;
    CHECK(cuts[1].position >= cutAt - 1e-9 && cuts[1].position < cutAt + kFrame, "cut lands at barStart(100) - lead");
    const double cut16 = 16 * kBar - kLead;
    CHECK(cuts[0].position >= cut16 - 1e-9 && cuts[0].position < cut16 + kFrame, "cut lands at barStart(16) - lead");

    g_context = "hard cuts, no track start";
    vj::Director late(testMap(), {}, false, 0);
    std::vector<Event> ev2 = sweep(late, 0, frameOf(20 * kBar));
    const Event *drop = firstWith(ev2, vj::Reason::Drop);
    CHECK(drop && drop->d.newFamily, "intro-end drop starts a family when no track start was announced");
}

void textures() {
    g_context = "textures";
    vj::Director dir(testMap(), {}, true, 0);
    std::vector<Event> ev = sweep(dir, 0, endFrame());
    std::vector<int> bars;
    for (const Event &e : ev)
        if (e.d.reason == vj::Reason::Texture) {
            bars.push_back(e.d.bar);
            CHECK(e.d.action == vj::Action::Blend && !e.d.longBlend, "texture blends");
        }
    CHECK(bars == std::vector<int>({40, 128}), "texture 41 fires at 40, 130 at 128");
    if (const Event *t = firstWith(ev, vj::Reason::Texture))
        CHECK(t->position >= 40 * kBar && t->position < 40 * kBar + kFrame + 1e-9, "on the boundary frame");

    // Tie: bar 44 is 4 bars from both 40 and 48 and snaps to the later.
    vj::TrackMap m = testMap(false);
    m.textureBars = {44, 104};
    vj::Director tie(m, {}, true, 0);
    std::vector<Event> ev2 = sweep(tie, 0, endFrame());
    bars.clear();
    for (const Event &e : ev2)
        if (e.d.reason == vj::Reason::Texture) bars.push_back(e.d.bar);
    // 104 lies 4 bars after the drop at 100: under the 8-bar minimum.
    CHECK(bars == std::vector<int>({48}), "texture 44 fires at 48; texture 104 is too close to the drop");
}

// First Cap bar after the drop at bar 16, with no textures.
int firstCap(vj::Pace pace) {
    vj::DirectorSettings s;
    s.pace = pace;
    vj::Director dir(testMap(false), s, true, 0);
    std::vector<Event> ev = sweep(dir, 0, frameOf(95 * kBar));
    const Event *c = firstWith(ev, vj::Reason::Cap);
    return c ? c->d.bar : -1;
}

void caps() {
    g_context = "caps";
    CHECK_EQ(vj::capBars(vj::Pace::Calmer), 64, "calmer cap");
    CHECK_EQ(vj::capBars(vj::Pace::Default), 32, "default cap");
    CHECK_EQ(vj::capBars(vj::Pace::Busier), 16, "busier cap");
    CHECK_EQ(firstCap(vj::Pace::Default), 48, "default: 32 bars after the drop at 16");
    CHECK_EQ(firstCap(vj::Pace::Busier), 32, "busier: 16 bars after");
    CHECK_EQ(firstCap(vj::Pace::Calmer), 80, "calmer: 64 bars after");

    // A drop-free map, so the cap is measured from the track start.
    vj::DirectorSettings s;
    vj::Director dir(testMap(false, false), s, true, 0);
    std::vector<Event> ev = sweep(dir, 0, frameOf(60 * kBar));
    const Event *c = firstWith(ev, vj::Reason::Cap);
    CHECK(c && c->d.bar == 32, "default cap 32 bars after the track start");
    CHECK(c && c->d.action == vj::Action::Blend && !c->d.longBlend && !c->d.newFamily, "cap is a plain blend");
}

void minimumGap() {
    const vj::Pace paces[] = {vj::Pace::Calmer, vj::Pace::Default, vj::Pace::Busier};
    for (vj::Pace pace : paces) {
        g_context = "minimum gap, pace " + std::to_string((int)pace);
        vj::DirectorSettings s;
        s.pace = pace;
        vj::Director dir(testMap(), s, true, 0);
        std::vector<Event> ev = sweep(dir, 0, endFrame());
        CHECK(ev.size() >= 4, "some changes");
        for (size_t i = 1; i < ev.size(); i++)
            CHECK(ev[i].d.bar - ev[i - 1].d.bar >= vj::kMinBarsBetweenChanges, "changes at least 8 bars apart");
        int lastBlend = -1000;
        for (const Event &e : ev) {
            if (e.d.action != vj::Action::Blend) continue;
            CHECK(e.d.bar - lastBlend >= vj::kMinBarsBetweenChanges, "blended changes at least 8 bars apart");
            lastBlend = e.d.bar;
            for (const vj::Drop &drop : dir.map().drops)
                CHECK(!(drop.bar >= e.d.bar && drop.bar - e.d.bar < vj::kMinBarsBetweenChanges),
                      "no blended change within 8 bars before a drop");
        }
        if (pace == vj::Pace::Busier) {
            // Busier would cap at 96 (16 bars after 80) without the drop shadow.
            for (const Event &e : ev)
                CHECK(e.d.action == vj::Action::HardCut || e.d.bar <= 92 || e.d.bar > 99,
                      "no boundary change at bars 93-99");
            vj::TrackMap noDrop = testMap();
            noDrop.drops = {{16, 6.0}};
            noDrop.biggestDrop = 0;
            vj::Director control(noDrop, s, true, 0);
            // Starts at bar 60 (track start there), caps at 80, then at 96.
            std::vector<Event> ev2 = sweep(control, frameOf(60 * kBar), frameOf(98 * kBar));
            bool at96 = false;
            for (const Event &e : ev2) at96 = at96 || (e.d.reason == vj::Reason::Cap && e.d.bar == 96);
            CHECK(at96, "control: without the drop, busier caps at 96");
        }
    }
}

void introOutro() {
    g_context = "intro and outro";
    vj::Director dir(testMap(), {}, true, 0);
    std::vector<Event> ev = sweep(dir, 0, endFrame());
    std::vector<int> bars;
    for (const Event &e : ev)
        if (e.d.reason == vj::Reason::IntroOutro) {
            bars.push_back(e.d.bar);
            CHECK(e.d.longBlend && e.d.action == vj::Action::Blend, "long blend");
        }
    CHECK(bars == std::vector<int>({192}), "outro changes only at 192");

    // A longer intro (0-47) with the drop at 48 and no track start.
    vj::TrackMap m = testMap(false);
    m.introEndBar = 48;
    m.drops = {{48, 6.0}, {100, 9.0}};
    for (int b = 16; b < 48; b++) m.kick[b] = 0;
    vj::Director late(m, {}, false, 0);
    std::vector<Event> ev2 = sweep(late, 0, frameOf(60 * kBar));
    bars.clear();
    for (const Event &e : ev2)
        if (e.d.reason == vj::Reason::IntroOutro) {
            bars.push_back(e.d.bar);
            CHECK(e.d.longBlend, "long blend");
        }
    CHECK(bars == std::vector<int>({32}), "intro changes only at 32");
    CHECK(firstWith(ev2, vj::Reason::Cap) == nullptr && firstWith(ev2, vj::Reason::Texture) == nullptr,
          "no kick-stretch rules in the intro");
}

void visuals() {
    g_context = "visuals";
    vj::Director dir(testMap(), {}, true, 0);
    CHECK(dir.visualAt(100 * kBar).flash == 0, "no flash before the cut has run");
    sweep(dir, 0, frameOf(100 * kBar - 0.05));  // the cut runs at barStart(100) - lead
    CHECK(dir.visualAt(95.5 * kBar).dim == 0, "no dim before the pause");
    CHECK(dir.visualAt(96 * kBar).dim < 0.01f, "dim starts at 0");
    CHECK(std::fabs(dir.visualAt(98 * kBar).dim - vj::kDimMax / 2) < 0.01f, "half dim mid-pause");
    CHECK(dir.visualAt(100 * kBar - 0.01).dim > vj::kDimMax - 0.01f, "near full dim at the end");
    CHECK(dir.visualAt(100 * kBar).dim == 0, "no dim from the drop on");
    CHECK(std::fabs(dir.visualAt(100 * kBar).flash - vj::kFlashPeak) < 1e-6f, "flash peak at the cut");
    CHECK(std::fabs(dir.visualAt(100 * kBar + 0.1).flash - vj::kFlashPeak / 2) < 1e-3f, "half way down");
    CHECK(dir.visualAt(100 * kBar + 0.2001).flash == 0, "gone after 0.2 s");
    CHECK(dir.visualAt(100 * kBar - 0.01).flash == 0, "none before");
    CHECK(dir.visualAt(16 * kBar).flash == 0, "no flash on a smaller drop");

    vj::DirectorSettings s;
    s.flashAllowed = false;
    dir.setSettings(s);
    CHECK(dir.visualAt(100 * kBar).flash == 0, "no flash when not allowed");
    s.flashAllowed = true;
    s.flashBiggestDrop = false;
    dir.setSettings(s);
    CHECK(dir.visualAt(100 * kBar).flash == 0, "no flash when the setting is off");

    // Off-grid drop: texture at 40, a 2-bar pause at 44-45, drop at 46.
    g_context = "off-grid drop";
    vj::TrackMap og = testMap(false);
    og.textureBars = {40};
    og.pauses = {{44, 2}, {96, 4}};
    og.kick[44] = og.kick[45] = 0;
    og.drops = {{16, 6.0}, {46, 7.0}, {100, 9.0}};
    og.biggestDrop = 2;
    vj::Director ogDir(og, {}, true, 0);
    std::vector<Event> ogEv = sweep(ogDir, 0, frameOf(50 * kBar));
    CHECK(firstWith(ogEv, vj::Reason::Texture) == nullptr, "no texture change at 40, 6 bars before the drop");
    const Event *ogCut = nullptr;
    for (const Event &e : ogEv)
        if (e.d.action == vj::Action::HardCut && e.d.bar == 46) ogCut = &e;
    CHECK(ogCut && ogCut->d.bar == 46 && ogCut->d.action == vj::Action::HardCut, "cut at 46");

    CHECK(ogDir.visualAt(45 * kBar).dim == 0, "a 2-bar pause does not dim");

    // Only pauses of kDimMinPauseBars (4) or more dim.
    g_context = "visuals";
    vj::TrackMap m = testMap();
    m.pauses.push_back({60, 1});
    m.pauses.push_back({70, 3});
    m.pauses.push_back({140, 4});
    vj::Director one(m, {}, false, 0);
    CHECK(one.visualAt(60.5 * kBar).dim == 0, "1-bar pause does not dim");
    CHECK(one.visualAt(72.5 * kBar).dim == 0, "3-bar pause does not dim");
    CHECK(std::fabs(one.visualAt(142 * kBar).dim - vj::kDimMax / 2) < 0.01f, "4-bar pause dims");
}

void seek() {
    g_context = "seek (review focus 2)";
    vj::Director dir(testMap(), {}, true, 0);
    sweep(dir, 0, frameOf(10.5 * kBar));
    const double target = 120 * kBar + 0.5;
    dir.noteSeek(target);
    const long f = frameOf(target);
    CHECK(dir.update(f * kFrame, kLead).action == vj::Action::None, "no decision on the first frame after the seek");
    std::vector<Event> ev = sweep(dir, f + 1, endFrame());
    for (const Event &e : ev) CHECK(e.d.action != vj::Action::HardCut, "no cut for a passed drop");
    for (const Event &e : ev) CHECK(e.d.bar >= 128, "nothing within 8 bars of the seek");
    CHECK(firstWith(ev, vj::Reason::Texture) && firstWith(ev, vj::Reason::Texture)->d.bar == 128,
          "texture 130 still fires at 128");

    g_context = "seek onto a cap boundary";
    vj::Director dir2(testMap(false), {}, true, 0);
    sweep(dir2, 0, frameOf(10.5 * kBar));
    dir2.noteSeek(112.5 * kBar);
    const long f2 = frameOf(112.5 * kBar);
    CHECK(dir2.update(f2 * kFrame, kLead).action == vj::Action::None, "no cap for the boundary the seek jumped over");

    g_context = "seek back";
    dir.noteSeek(90 * kBar + 0.2);
    std::vector<Event> back = sweep(dir, frameOf(90 * kBar + 0.2) + 1, frameOf(101 * kBar));
    const Event *cut = firstWith(back, vj::Reason::BiggestDrop);
    CHECK(cut && cut->d.action == vj::Action::HardCut, "seeking back before a drop re-arms it");
}

void flashOnce() {
    g_context = "flash once";
    vj::Director dir(testMap(), {}, true, 0);
    sweep(dir, 0, frameOf(101 * kBar));
    CHECK(std::fabs(dir.visualAt(100 * kBar).flash - vj::kFlashPeak) < 1e-6f, "flash after the cut");
    dir.noteSeek(90 * kBar);
    std::vector<Event> again = sweep(dir, frameOf(90 * kBar), frameOf(101 * kBar));
    const Event *cut = firstWith(again, vj::Reason::BiggestDrop);
    CHECK(cut && cut->d.action == vj::Action::HardCut, "the cut fires again after a seek back");
    CHECK(dir.visualAt(100 * kBar).flash == 0, "but no second flash");
    CHECK(dir.visualAt(100 * kBar + 0.05).flash == 0, "none in the window either");

    g_context = "cancel flash";
    vj::Director locked(testMap(), {}, true, 0);
    sweep(locked, 0, frameOf(100 * kBar - 0.05));
    locked.cancelFlash();
    CHECK(locked.visualAt(100 * kBar).flash == 0, "cancelled flash shows nothing");

    g_context = "seek into the flash window";
    vj::Director into(testMap(), {}, true, 0);
    sweep(into, 0, frameOf(90 * kBar));
    into.noteSeek(100 * kBar + 0.05);
    std::vector<Event> ev = sweep(into, frameOf(100 * kBar + 0.05), frameOf(101 * kBar));
    CHECK(ev.empty(), "no cut for the drop just passed");
    CHECK(into.visualAt(100 * kBar + 0.05).flash == 0 && into.visualAt(100 * kBar + 0.1).flash == 0, "no flash");
}

void frameGap() {
    g_context = "frame gap";
    vj::Director dir(testMap(), {}, true, 0);
    sweep(dir, 0, frameOf(10 * kBar) + 1);
    const long f = frameOf(120 * kBar);
    CHECK(dir.update(f * kFrame, kLead).action == vj::Action::None, "jump from bar 10 to 120: no decision");
    std::vector<Event> ev = sweep(dir, f + 1, endFrame());
    for (const Event &e : ev) CHECK(e.d.action != vj::Action::HardCut, "no late cut for 16 or 100");
    CHECK(!ev.empty() && ev[0].d.reason == vj::Reason::Texture && ev[0].d.bar == 128, "texture at 128 resumes");

    g_context = "frame gap backwards";
    const double p = (frameOf(150 * kBar) - 1) * kFrame;
    vj::Director back(testMap(), {}, false, 0);
    sweep(back, 0, 1);
    back.noteSeek(p);
    CHECK(back.update(p, kLead).action == vj::Action::None, "at 150");
    CHECK(back.update(90 * kBar, kLead).action == vj::Action::None, "back to 90: nothing");
    std::vector<Event> ev2 = sweep(back, frameOf(90 * kBar) + 1, frameOf(101 * kBar));
    const Event *cut = firstWith(ev2, vj::Reason::BiggestDrop);
    CHECK(cut != nullptr, "drop at 100 armed again after the backward jump");
    CHECK(ev2.size() == 1, "and nothing else (96 is in its shadow)");
}

void shortIntro() {
    g_context = "short intro";
    vj::TrackMap m = testMap(false);
    m.introEndBar = 3;
    for (int b = 3; b < 16; b++) m.kick[b] = 1;
    m.drops = {{3, 6.0}, {100, 9.0}};
    vj::Director dir(m, {}, true, 0);
    CHECK(dir.update(0, kLead).action == vj::Action::None, "no track start 3 bars before the drop");
    std::vector<Event> ev = sweep(dir, 1, frameOf(5 * kBar));
    CHECK(ev.size() == 1 && ev[0].d.action == vj::Action::HardCut && ev[0].d.bar == 3, "the cut at 3");
    CHECK(!ev.empty() && ev[0].d.newFamily, "the drop starts the family");
    std::vector<Event> later = sweep(dir, frameOf(5 * kBar), endFrame());
    const Event *big = firstWith(later, vj::Reason::BiggestDrop);
    CHECK(big && !big->d.newFamily, "later drops keep the family");
}

// The first drop is after the intro end (a tease before it): with no track
// start announced, the first drop starts the family, later drops do not.
void firstDropAfterIntroEnd() {
    g_context = "first drop after the intro end";
    vj::TrackMap m = testMap(false);
    m.introEndBar = 13;
    for (int b = 13; b < 16; b++) m.kick[b] = 1;
    m.pauses = {};
    m.drops = {{76, 6.0}, {120, 9.0}};
    m.biggestDrop = 1;
    vj::Director dir(m, {}, false, 0);
    std::vector<Event> cuts;
    for (const Event &e : sweep(dir, 0, endFrame()))
        if (e.d.action == vj::Action::HardCut) cuts.push_back(e);
    CHECK_EQ(cuts.size(), 2, "two cuts");
    if (cuts.size() != 2) return;
    CHECK(cuts[0].d.bar == 76 && cuts[0].d.newFamily, "the bar-76 cut starts the family");
    CHECK(cuts[1].d.bar == 120 && !cuts[1].d.newFamily, "the later drop keeps the family");
}

void repeats() {
    g_context = "repeats (review focus 4)";
    vj::Director dir(testMap(), {}, true, 0);
    CHECK(dir.update(0, kLead).reason == vj::Reason::TrackStart, "track start");
    CHECK(dir.update(0, kLead).action == vj::Action::None, "same position: nothing");

    sweep(dir, 1, frameOf(40 * kBar));
    const double p40 = frameOf(40 * kBar) * kFrame;
    CHECK(dir.update(p40, kLead).reason == vj::Reason::Texture, "texture at 40");
    CHECK(dir.update(p40, kLead).action == vj::Action::None, "same position again: nothing");
    int fired = 0;
    for (int i = 0; i < 300; i++) fired += dir.update(p40, kLead).action != vj::Action::None;
    CHECK_EQ(fired, 0, "frozen at bar 40 for 300 frames");

    sweep(dir, frameOf(40 * kBar) + 1, frameOf(100 * kBar - 0.05));
    const double frozen = frameOf(100 * kBar - 0.05) * kFrame;
    fired = 0;
    for (int i = 0; i < 300; i++) fired += dir.update(frozen, kLead).action != vj::Action::None;
    CHECK_EQ(fired, 0, "frozen just after the cut for 300 frames");
}

void manualChange() {
    g_context = "manual change";
    // Drop-free, texture-free map: caps at 32, 64, 96 ... from the track start.
    vj::Director control(testMap(false, false), {}, true, 0);
    std::vector<Event> c0 = sweep(control, 0, frameOf(70 * kBar));
    CHECK(c0.size() == 3 && c0[1].d.bar == 32 && c0[2].d.bar == 64, "control caps at 32 and 64");

    vj::Director dir(testMap(false, false), {}, true, 0);
    sweep(dir, 0, frameOf(50.5 * kBar));
    dir.noteManualChange(50.5 * kBar);
    std::vector<Event> ev = sweep(dir, frameOf(50.5 * kBar), endFrame());
    CHECK(!ev.empty() && ev[0].d.reason == vj::Reason::Cap, "a cap follows");
    CHECK(!ev.empty() && ev[0].d.bar == 96, "next cap at the first 16-bar boundary from 82 (96)");
    for (const Event &e : ev) CHECK(e.d.bar >= 82, "nothing before bar 82");
}

void status() {
    g_context = "status";
    vj::Director dir(testMap(), {}, true, 0);
    sweep(dir, 0, frameOf(20 * kBar));
    vj::Status st = dir.status(21.5 * kBar);
    CHECK_EQ(st.bar, 21, "bar");
    CHECK_EQ(st.phrasePos, 5, "position in the 16-bar phrase");
    CHECK(st.kick, "kick on");
    CHECK(std::fabs(st.nextDropSeconds - (100 - 21.5) * kBar) < 1e-6, "next drop distance");
    CHECK(st.lastReason == vj::Reason::Drop, "last reason");
    CHECK(st.pace == vj::Pace::Default, "pace");
    CHECK(dir.status(97.5 * kBar).kick == false, "kick off in the pause");
    CHECK(dir.status(150 * kBar).nextDropSeconds < 0, "no drop ahead");
    CHECK(std::string(vj::reasonName(vj::Reason::BiggestDrop)) == "biggest drop", "reason name");
    CHECK(std::string(vj::reasonName(vj::Reason::IntroOutro)) == "intro/outro", "reason name");
    CHECK(std::string(vj::reasonName(vj::Reason::TrackStart)) == "track start", "reason name");
    CHECK(dir.map().barStarts.size() == 200, "map accessor");
}

void emptyMap() {
    g_context = "empty map";
    vj::Director dir(vj::TrackMap{}, {}, false, 0);
    int fired = 0;
    for (int i = 0; i < 120; i++) fired += dir.update(i * kFrame, kLead).action != vj::Action::None;
    CHECK_EQ(fired, 0, "nothing on an empty map");
    CHECK(dir.visualAt(1).dim == 0 && dir.visualAt(1).flash == 0, "no visuals");
    CHECK_EQ(dir.status(1).bar, -1, "no bar");
}

void loadTimeAverage() {
    g_context = "load time average";
    vj::LoadTimeAverage a;
    CHECK(a.seconds() == vj::kInitialLoadSeconds, "starts at the initial load time");
    a.add(0.01);
    CHECK(a.seconds() == 0.01, "one sample");
    a.add(0.03);
    CHECK(std::abs(a.seconds() - 0.02) < 1e-12, "average of two");
    a.add(-1);
    a.add(std::nan(""));
    CHECK_EQ(a.count(), 2, "negative and NaN ignored");
    for (int i = 0; i < vj::kLoadTimeAverageCount; i++) a.add(0.05);
    CHECK(std::abs(a.seconds() - 0.05) < 1e-12, "older samples drop out after five");
    a.add(0.10);
    CHECK(std::abs(a.seconds() - 0.06) < 1e-12, "moving: the oldest is replaced");
    CHECK_EQ(a.count(), vj::kLoadTimeAverageCount, "at most five samples");
    for (int i = 0; i < vj::kLoadTimeAverageCount; i++) a.add(2.0);
    CHECK(a.seconds() == vj::kMaxHardCutLeadSeconds, "capped");
}

void punchLead() {
    g_context = "punch lead";
    CHECK(std::abs(vj::punchHardCutLead(0.03, 0) - 0.09) < 1e-12, "load lead plus the lead-in");
    CHECK(std::abs(vj::punchHardCutLead(0.03, kFrame) - (0.09 + kFrame)) < 1e-12, "plus one frame");
    CHECK(std::abs(vj::punchHardCutLead(0.03, 0.5) - (0.09 + vj::kMaxFrameLeadSeconds)) < 1e-12, "frame part capped");
    CHECK(std::abs(vj::punchHardCutLead(0.03, -1) - 0.09) < 1e-12, "negative frame counts as 0");
    CHECK(std::abs(vj::punchHardCutLead(0.03, std::nan("")) - 0.09) < 1e-12, "NaN frame counts as 0");
    CHECK(vj::kPunchLeadInSeconds < vj::kPunchSeconds, "switch point inside the punch");

    // Swept at 60 fps with the punch lead, the cut decision for bar 100 comes so
    // that decision + load + lead-in (the switch point) lies in (kick - frame, kick].
    vj::Director dir(testMap(), {}, true, 0);
    const double load = 0.05, lead = vj::punchHardCutLead(load, kFrame);
    std::vector<Event> ev = sweep(dir, 0, endFrame(), lead);
    const Event *big = firstWith(ev, vj::Reason::BiggestDrop);
    CHECK(big != nullptr && big->d.action == vj::Action::HardCut, "biggest drop still a hard cut");
    if (big) {
        const double kick = 100 * kBar;
        const double switchAt = big->position + load + vj::kPunchLeadInSeconds;
        CHECK(switchAt > kick - kFrame - 1e-9 && switchAt <= kick + 1e-9, "switch point in (kick - frame, kick]");
    }
}

// The punch shader bakes its numbers in; every `const float kPunch*` added by
// the projectM patch must equal the vj:: constant of the same name.
void punchShaderConstants() {
    g_context = "punch shader constants";
    std::string here = __FILE__;
    const std::string path = here.substr(0, here.find_last_of('/')) + "/../patches/projectm-4.1.8-soft-transitions.patch";
    std::ifstream in(path);
    CHECK(in.good(), "patch readable");
    const std::pair<const char *, double> known[] = {
        {"kPunchSeconds", vj::kPunchSeconds}, {"kPunchLeadInSeconds", vj::kPunchLeadInSeconds},
        {"kPunchZoom", vj::kPunchZoom}, {"kPunchBrightness", vj::kPunchBrightness}, {"kPunchBlur", vj::kPunchBlur}};
    const std::string prefix = "+const float ";
    std::string line;
    int found = 0;
    while (std::getline(in, line)) {
        if (line.compare(0, prefix.size() + 6, prefix + "kPunch") != 0) continue;
        const size_t eq = line.find('=');
        std::string name = line.substr(prefix.size(), eq == std::string::npos ? 0 : eq - prefix.size());
        while (!name.empty() && name.back() == ' ') name.pop_back();
        const double value = eq == std::string::npos ? std::nan("") : std::strtod(line.c_str() + eq + 1, nullptr);
        bool matched = false;
        for (const auto &k : known)
            if (name == k.first) {
                matched = true;
                CHECK(std::abs(value - k.second) < 1e-6, (name + " matches vj::" + name).c_str());
            }
        CHECK(matched, (name + " has a vj:: constant").c_str());
        found++;
    }
    CHECK_EQ(found, 4, "lead-in, zoom, brightness, blur in the shader");
}

} // namespace

int main() {
    g_context = "constants";
    CHECK(vj::kMinBarsBetweenChanges == 8 && vj::kTextureSnapBars == 8 && vj::kTextureWindowBars == 4, "rules");
    CHECK(vj::kCapBoundaryBars == 16 && vj::kIntroOutroBoundaryBars == 32 && vj::kDropShadowBars == 8, "boundaries");
    CHECK(vj::kDimMax == 0.45f && vj::kFlashPeak == 0.6f && vj::kFlashSeconds == 0.2, "visuals");
    CHECK(vj::kDimMinPauseBars == 4, "dim only on 4+ bar pauses");
    CHECK(vj::kAnalysisHoldoffSeconds == 5.0 && vj::kMaxAnalysedSeconds == 1200.0, "analysis gates");
    CHECK(vj::kPositionOffsetSeconds == 0.0 && vj::kLongBlendSeconds == 8.0, "timing");
    CHECK(vj::kMaxFrameGapSeconds == 0.5 && vj::kStatusPhraseBars == 16, "frame gap, status phrase");
    CHECK(vj::kMaxHardCutLeadSeconds == 0.25, "hard-cut lead cap");
    CHECK(vj::kLoadTimeAverageCount == 5 && vj::kInitialLoadSeconds == 0.03, "load time average");
    CHECK(vj::kPunchSeconds == 0.26 && vj::kPunchLeadInSeconds == 0.06, "punch timing");
    CHECK(vj::kPunchZoom == 0.08f && vj::kPunchBrightness == 0.15f && vj::kPunchBlur == 0.10f, "punch look");

    trackStart();
    hardCuts();
    textures();
    caps();
    minimumGap();
    introOutro();
    visuals();
    seek();
    flashOnce();
    frameGap();
    shortIntro();
    firstDropAfterIntroEnd();
    repeats();
    manualChange();
    punchLead();
    punchShaderConstants();
    status();
    emptyMap();
    loadTimeAverage();

    TEST_MAIN_END();
}
