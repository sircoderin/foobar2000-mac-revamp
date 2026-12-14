#include "TestHarness.h"
#include "../src/Core/SlowPresetCore.h"
#include "../src/Core/PresetCycleCore.h"

#include <cmath>

using milk::DrawTimer;
using milk::DrawVerdict;

namespace {

const double kFrame = 1.0 / 60.0;

// Feeds frames of `ms` from t for `seconds`; returns the time after the last frame.
double feed(DrawTimer &t, double start, double seconds, double ms, bool steady = true) {
    double now = start;
    const int n = (int)std::lround(seconds / kFrame);
    for (int i = 0; i < n; i++) {
        t.add(now, ms, steady);
        now += kFrame;
    }
    return now;
}

bool near(double a, double b, double eps = 0.05) { return std::fabs(a - b) < eps; }

} // namespace

int main() {
    {
        g_context = "fresh";
        DrawTimer t;
        t.reset(0);
        CHECK(t.verdict() == DrawVerdict::Unknown, "unknown before any frame");
        CHECK(t.averageMs() < 0, "no average before any frame");
    }
    {
        g_context = "warm-up ignored";
        DrawTimer t;
        t.reset(10.0);
        // Heavy first half second (shader compiles, texture uploads), then light frames.
        double now = feed(t, 10.0, milk::kSlowWarmupSeconds - 0.01, 40.0);
        CHECK(t.averageMs() < 0, "warm-up frames not averaged");
        now = feed(t, now + 0.02, milk::kSlowWindowSeconds + 0.2, 5.0);
        CHECK(t.verdict() == DrawVerdict::Fine, "light after warm-up -> fine");
        CHECK(near(t.averageMs(), 5.0), "average of the light frames");
    }
    {
        g_context = "unsteady ignored";
        DrawTimer t;
        t.reset(0);
        double now = feed(t, 0, 1.0, 5.0);
        now = feed(t, now, 3.0, 40.0, false);   // a long blend or resizes: not counted
        CHECK(t.verdict() == DrawVerdict::Unknown, "unsteady frames do not fill the window");
        now = feed(t, now, 1.6, 5.0);
        CHECK(t.verdict() == DrawVerdict::Fine, "steady frames on both sides fill it");
        CHECK(near(t.averageMs(), 5.0), "unsteady frames not in the average");
    }
    {
        g_context = "verdict after window";
        DrawTimer t;
        t.reset(0);
        double now = feed(t, 0, milk::kSlowWarmupSeconds + 0.05, 20.0);
        now = feed(t, now, milk::kSlowWindowSeconds - 0.3, 20.0);
        CHECK(t.verdict() == DrawVerdict::Unknown, "under the window: no verdict yet");
        now = feed(t, now, 0.4, 20.0);
        CHECK(t.verdict() == DrawVerdict::Slow, "over budget for the window -> slow");
        now = feed(t, now, 5.0, 3.0);
        CHECK(t.verdict() == DrawVerdict::Slow, "slow sticks until reset");
    }
    {
        g_context = "at budget";
        DrawTimer t;
        t.reset(0);
        feed(t, 0, 4.0, milk::kSlowBudgetMs);
        CHECK(t.verdict() == DrawVerdict::Fine, "exactly the budget is not over it");
    }
    {
        g_context = "reset on load";
        DrawTimer t;
        t.reset(0);
        double now = feed(t, 0, 4.0, 25.0);
        CHECK(t.verdict() == DrawVerdict::Slow, "slow preset");
        t.reset(now);
        CHECK(t.verdict() == DrawVerdict::Unknown, "reset clears the verdict");
        CHECK(t.averageMs() < 0, "reset clears the average");
        feed(t, now, 4.0, 5.0);
        CHECK(t.verdict() == DrawVerdict::Fine, "next preset judged on its own frames");
    }
    {
        g_context = "single hitch";
        DrawTimer t;
        t.reset(0);
        double now = feed(t, 0, 1.0, 5.0);
        t.add(now, 40.0, true);
        now += kFrame;
        now = feed(t, now, 1.6, 5.0);
        CHECK(t.verdict() == DrawVerdict::Fine, "one 40 ms hitch in 2 s of 5 ms frames is not slow");
        DrawTimer u;
        u.reset(0);
        now = feed(u, 0, 1.0, 5.0);
        u.add(now, 2000.0, true);   // a 2 s stall (system hiccup), capped
        now = feed(u, now + 0.05, 1.6, 5.0);
        CHECK(u.verdict() == DrawVerdict::Fine, "one huge stall is capped, not slow");
    }
    {
        g_context = "rolling window";
        DrawTimer t;
        t.reset(0);
        double now = feed(t, 0, 4.0, 5.0);
        CHECK(t.verdict() == DrawVerdict::Fine, "light so far");
        now = feed(t, now, milk::kSlowWindowSeconds + 0.1, 20.0);
        CHECK(t.verdict() == DrawVerdict::Slow, "turns heavy later -> slow over the last window");
    }
    {
        g_context = "paused gap";
        DrawTimer t;
        t.reset(0);
        double now = feed(t, 0, 1.5, 20.0);
        t.add(now + 30.0, 20.0, true);   // 30 s without frames (paused, hidden) counts one frame
        CHECK(t.verdict() == DrawVerdict::Unknown, "a gap never fills the window");
    }
    {
        g_context = "drawLine";
        CHECK(milk::drawLine(6.24) == "Draw: 6.2 ms", "one decimal");
        CHECK(milk::drawLine(-1) == "Draw: -", "dash before a value");
    }
    {
        g_context = "relative path";
        CHECK(milk::presetPathInFolder("/p/presets/a/b.milk", "/p/presets") == "a/b.milk", "inside");
        CHECK(milk::presetPathInFolder("/p/presets/a/b.milk", "/p/presets/") == "a/b.milk", "trailing slash");
        CHECK(milk::presetPathInFolder("/p/presets2/b.milk", "/p/presets").empty(), "sibling folder");
        CHECK(milk::presetPathInFolder("/q/b.milk", "/p/presets").empty(), "outside");
        CHECK(milk::presetPathInFolder("/p/presets", "/p/presets").empty(), "the folder itself");
        CHECK(milk::presetRelativePath("/q/b.milk", "/p/presets") == "/q/b.milk", "shown store keeps its full-path fallback");
        // The scan returns symlink-resolved paths (/tmp -> /private/tmp): the resolved folder first.
        const std::vector<std::string> folders = {"/private/tmp/presets", "/tmp/presets"};
        CHECK(milk::presetPathInFolders("/private/tmp/presets/a.milk", folders) == "a.milk", "resolved folder");
        CHECK(milk::presetPathInFolders("/tmp/presets/a.milk", folders) == "a.milk", "as-given folder");
        CHECK(milk::presetPathInFolders("/elsewhere/a.milk", folders).empty(), "in neither");
    }
    {
        g_context = "list";
        auto l = milk::parseSlowList("a/b.milk\n\nc.milk\r\na/b.milk\n");
        CHECK_EQ(l.size(), 2, "blank lines and duplicates dropped");
        CHECK(l.size() == 2 && l[0] == "a/b.milk" && l[1] == "c.milk", "order kept, CR stripped");
        CHECK(milk::parseSlowList("").empty(), "empty");
        CHECK(milk::addToSlowList("", "a.milk") == "a.milk", "first entry");
        CHECK(milk::addToSlowList("a.milk", "b.milk") == "a.milk\nb.milk", "appended");
        CHECK(milk::addToSlowList("a.milk\nb.milk", "a.milk") == "a.milk\nb.milk", "already listed");
        CHECK(milk::addToSlowList("a.milk", "") == "a.milk", "empty path ignored");
        CHECK(milk::addToSlowList("a.milk", "x\ny") == "a.milk", "path with a newline ignored");
    }
    {
        g_context = "flags";
        std::vector<std::string> paths = {"/f/a.milk", "/f/s/b.milk", "/f/c.milk"};
        auto f = milk::slowFlags(paths, {"/f"}, {"s/b.milk", "gone.milk"});
        CHECK(f.size() == 3 && !f[0] && f[1] && !f[2], "listed relative paths flagged");
        auto moved = milk::slowFlags({"/g/a.milk", "/g/s/b.milk"}, {"/g"}, {"s/b.milk"});
        CHECK(moved.size() == 2 && moved[1], "a moved folder keeps the list");
        auto resolved = milk::slowFlags({"/private/tmp/p/s/b.milk"}, {"/private/tmp/p", "/tmp/p"}, {"s/b.milk"});
        CHECK(resolved.size() == 1 && resolved[0], "symlink-resolved scan paths still match");
        auto c = milk::combineExclusions({true, false, false}, {false, true, false});
        CHECK(c.size() == 3 && c[0] && c[1] && !c[2], "missing textures OR slow");
        auto d = milk::combineExclusions({true, false}, {});
        CHECK(d.size() == 2 && d[0] && !d[1], "no slow flags keeps the missing ones");
    }
    {
        g_context = "cycle re-apply";
        milk::PresetCycle q({"/f/a.milk", "/f/b.milk", "/f/c.milk", "/f/d.milk"}, 1);
        CHECK_EQ(q.setExcluded({false, true, false, false}), 1, "missing texture");
        CHECK_EQ(q.setExcluded({false, true, true, false}), 2, "plus a slow one");
        CHECK(q.isExcluded(1) && q.isExcluded(2), "both excluded");
        CHECK_EQ(q.setExcluded({false, true, false, false}), 1, "forget slow keeps the missing one");
        CHECK(q.isExcluded(1) && !q.isExcluded(2), "slow one usable again");
        CHECK(q.setCurrent(2), "forgotten preset can be shown again");
        CHECK(!q.setCurrent(1), "missing-texture preset still blocked");
        CHECK_EQ(q.setExcluded({false, false, false, false}), 0, "nothing excluded");
        CHECK(q.setCurrent(1), "clearing every exclusion frees them");
    }
    {
        g_context = "cycle everything excluded";
        milk::PresetCycle q({"/f/a.milk", "/f/b.milk", "/f/c.milk"}, 1);
        q.setExcluded({true, false, false});
        CHECK_EQ(q.setExcluded({true, true, true}), 0, "excluding all is ignored");
        CHECK(q.isExcluded(0) && !q.isExcluded(1), "the previous exclusions stay");
        int n = q.next();
        CHECK(n == 1 || n == 2, "still cycles the usable ones");
    }
    {
        g_context = "fresh cycle, everything excluded";
        // Launch: missing textures + slow cover every preset. The texture exclusions must hold.
        milk::PresetCycle q({"/f/a.milk", "/f/b.milk", "/f/c.milk"}, 1);
        CHECK_EQ(milk::applyPresetExclusions(q, {true, false, false}, {false, true, true}), 1,
                 "falls back to the missing-texture flags");
        CHECK(q.isExcluded(0) && !q.isExcluded(1) && !q.isExcluded(2), "only the missing one excluded");
        CHECK(!q.setCurrent(0), "broken-texture preset not pickable");
        CHECK_EQ(milk::applyPresetExclusions(q, {true, false, false}, {false, true, false}), 2, "combined when usable");
        CHECK(q.isExcluded(1), "slow one excluded");
        CHECK_EQ(milk::applyPresetExclusions(q, {false, false, false}, {}), 0, "nothing to exclude");
        CHECK(q.setCurrent(0), "everything usable again");
    }
    {
        g_context = "step to usable";
        milk::PresetCycle q({"/f/a.milk", "/f/b.milk", "/f/c.milk", "/f/d.milk"}, 1);
        q.setExcluded({false, true, false, false});
        CHECK_EQ(q.stepToUsable(1), 2, "next usable after an excluded preset");
        CHECK_EQ(q.current(), 2, "made current");
        q.setExcluded({false, false, false, false});
        CHECK(q.setCurrent(1), "not marked as a load failure");
        q.setExcluded({true, true, true, false});
        CHECK_EQ(q.stepToUsable(3), 3, "wraps to itself when it is the only usable one");
        CHECK_EQ(q.stepToUsable(9), -1, "out of range");
    }
    {
        g_context = "cycle load failures stay failed";
        milk::PresetCycle q({"/f/a.milk", "/f/b.milk", "/f/c.milk"}, 1);
        q.skipFailed(1);
        q.setExcluded({false, false, true});
        q.setExcluded({false, false, false});
        CHECK(!q.setCurrent(1), "a load failure is not freed by clearing exclusions");
        CHECK(q.setCurrent(2), "the excluded one is");
        CHECK_EQ(q.setExcluded({true, false, true}), 0, "excluded + failed leave nothing -> ignored");
    }
    {
        g_context = "defer skip before a drop";
        const double lead = 0.12, blend = 2.7;
        CHECK(!milk::shouldDeferSlowSkip(-1, blend, lead), "no drop ahead: skip now");
        CHECK(milk::shouldDeferSlowSkip(0.5, blend, lead), "drop within the blend: defer");
        CHECK(milk::shouldDeferSlowSkip(blend + lead + milk::kSlowSkipDropMarginSeconds - 0.01, blend, lead),
              "drop just inside blend + lead + margin: defer");
        CHECK(!milk::shouldDeferSlowSkip(blend + lead + milk::kSlowSkipDropMarginSeconds + 0.01, blend, lead),
              "drop past blend + lead + margin: skip now");
        CHECK(milk::shouldDeferSlowSkip(0, 0, 0), "drop now, cut transition: defer");
        CHECK(!milk::shouldDeferSlowSkip(NAN, blend, lead), "NaN: skip now");
    }
    TEST_MAIN_END();
}
