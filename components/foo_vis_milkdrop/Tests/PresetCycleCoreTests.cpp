#include "TestHarness.h"
#include "../src/Core/PresetCycleCore.h"
#include <algorithm>
#include <vector>
#include <string>

int main() {
    g_context = "sort";
    CHECK(milk::sortPresetPaths({"b.milk","A.MILK","x.txt","c.prjm"}) == std::vector<std::string>({"A.MILK","b.milk","c.prjm"}), "filter+sort");

    g_context = "cycle";
    milk::PresetCycle c({"a","b","c"}, 1);
    CHECK(c.current() == 0, "start 0");
    CHECK(c.next() == 1, "next");
    CHECK(c.previous() == 0, "prev");
    CHECK(c.previous() == 2, "prev wraps");
    for (int i = 0; i < 50; i++) { int before = c.current(); CHECK(c.random() != before, "random no repeat"); }

    g_context = "auto";
    c.setLocked(true); CHECK(!c.shouldAutoAdvance(25, 20), "locked");
    c.setLocked(false); CHECK(c.shouldAutoAdvance(20, 20), "at interval");
    CHECK(!c.shouldAutoAdvance(19.9, 20), "before interval");
    CHECK(!c.shouldAutoAdvance(100, 0), "interval 0");

    g_context = "failed";
    milk::PresetCycle f({"a","b","c"}, 1);
    CHECK(f.skipFailed(0) == 1, "skip 0");
    CHECK(f.skipFailed(1) == 2, "skip 1");
    CHECK(f.skipFailed(2) == -1, "all failed");
    CHECK(f.next() == -1, "next all failed");
    CHECK(f.random() == -1, "random all failed");

    milk::PresetCycle g({"a","b","c"}, 1);
    CHECK(g.skipFailed(2) == 0, "non-current failure marks, wraps to 0");
    for (int i = 0; i < 20; i++) CHECK(g.next() != 2, "next never lands on failed");

    g_context = "empty";
    milk::PresetCycle e({}, 1);
    CHECK(e.empty(), "empty");
    CHECK(e.current() == -1, "cur -1");
    CHECK(e.next() == -1, "next -1");
    CHECK(e.previous() == -1, "prev -1");
    CHECK(e.random() == -1, "random -1");

    g_context = "indexOf";
    CHECK(c.indexOf("b") == 1, "found");
    CHECK(c.indexOf("zz") == -1, "absent");

    g_context = "shuffle";
    milk::PresetCycle s({"a","b","c"}, 7);
    s.setShuffle(true);
    for (int i = 0; i < 50; i++) { int before = s.current(); CHECK(s.next() != before, "shuffle next no repeat"); }
    milk::PresetCycle h({"a","b","c","d"}, 3);
    h.setShuffle(true);
    int p0 = h.current(); int p1 = h.next(); int p2 = h.next();
    CHECK(h.previous() == p1, "shuffle prev history 1");
    CHECK(h.previous() == p0, "shuffle prev history 2");
    (void)p2;

    g_context = "setCurrent";
    milk::PresetCycle r({"a","b","c"}, 1);
    CHECK(r.setCurrent(2) && r.current() == 2, "jump");
    CHECK(r.pathAt(2) == "c" && r.pathAt(9).empty(), "pathAt");
    CHECK(!r.setCurrent(3) && !r.setCurrent(-1) && r.current() == 2, "out of range keeps current");
    r.skipFailed(1);
    CHECK(!r.setCurrent(1), "failed not selectable");
    CHECK(r.setCurrent(0) && r.next() == 2, "next from jumped index skips failed");

    // Similar mode: P/<Category>/<Style>/<preset>.
    // 0-2 A/x, 3-4 A/y, 5-6 B/z (sorted order).
    const std::vector<std::string> pack = {
        "P/A/x/1.milk","P/A/x/2.milk","P/A/x/3.milk",
        "P/A/y/1.milk","P/A/y/2.milk",
        "P/B/z/1.milk","P/B/z/2.milk"};
    auto folderOfIdx = [](int i) { return i <= 2 ? 0 : (i <= 4 ? 1 : 2); };

    g_context = "similar-grouping";
    {
        milk::PresetCycle q(pack, 1);
        CHECK(q.folderCount() == 3, "three folders");
        CHECK(q.folderOf(0) == 0 && q.folderOf(4) == 1 && q.folderOf(6) == 2, "folder ids");
    }

    g_context = "similar-shuffle";
    for (uint32_t seed = 1; seed <= 40; seed++) {
        milk::PresetCycle q(pack, seed);
        q.setShuffle(true);
        q.setSimilar(true);
        q.setCurrent(0);
        std::vector<int> seq = {0};
        for (int i = 0; i < 6; i++) seq.push_back(q.next());
        std::vector<int> sorted = seq;
        std::sort(sorted.begin(), sorted.end());
        CHECK(sorted == std::vector<int>({0,1,2,3,4,5,6}), "no repeats within a run");
        CHECK(folderOfIdx(seq[1]) == 0 && folderOfIdx(seq[2]) == 0, "stays in folder until exhausted");
        CHECK(folderOfIdx(seq[3]) == 1 && folderOfIdx(seq[4]) == 1, "sibling folder before another category");
        CHECK(folderOfIdx(seq[5]) == 2 && folderOfIdx(seq[6]) == 2, "other category last");
        int after = q.next();
        CHECK(after >= 0 && after != seq[6], "continues after everything shown");
        CHECK(folderOfIdx(after) != 2, "new run moves on rather than repeating the folder");
    }

    g_context = "similar-random";
    {
        milk::PresetCycle q(pack, 5);
        q.setShuffle(true);
        q.setSimilar(true);
        q.setCurrent(3);
        int a = q.random();
        CHECK(a == 4, "R stays in folder");
        int b = q.random();
        CHECK(folderOfIdx(b) == 0, "then sibling folder");
    }

    g_context = "similar-sequential";
    {
        milk::PresetCycle q(pack, 1);
        q.setSimilar(true);
        q.setCurrent(1);
        std::vector<int> seq;
        for (int i = 0; i < 6; i++) seq.push_back(q.next());
        CHECK(seq == std::vector<int>({2,0,3,4,5,6}), "alphabetical within folder, then next folder");
    }

    g_context = "similar-failed";
    {
        milk::PresetCycle q(pack, 3);
        q.setShuffle(true);
        q.setSimilar(true);
        q.skipFailed(2);          // marks 2, moves to 3
        q.setCurrent(0);
        for (int i = 0; i < 30; i++) CHECK(q.next() != 2, "failed preset skipped");
    }

    g_context = "similar-single-folder";
    {
        milk::PresetCycle q({"P/s/a.milk","P/s/b.milk","P/s/c.milk"}, 9);
        q.setShuffle(true);
        q.setSimilar(true);
        std::vector<int> seq = {q.current()};
        seq.push_back(q.next());
        seq.push_back(q.next());
        std::vector<int> sorted = seq;
        std::sort(sorted.begin(), sorted.end());
        CHECK(sorted == std::vector<int>({0,1,2}), "single folder covers all without repeats");
        for (int i = 0; i < 20; i++) { int before = q.current(); CHECK(q.next() != before, "keeps going"); }
        milk::PresetCycle s2({"P/s/a.milk","P/s/b.milk","P/s/c.milk"}, 9);
        s2.setSimilar(true);
        CHECK(s2.next() == 1 && s2.next() == 2 && s2.next() == 0, "single folder sequential");
    }

    g_context = "similar-off";
    {
        milk::PresetCycle q(pack, 1);
        q.setSimilar(false);
        q.setCurrent(2);
        CHECK(q.next() == 3 && q.next() == 4 && q.previous() == 3, "old sequential behaviour");
        milk::PresetCycle a(pack, 11), b(pack, 11);
        a.setShuffle(true); b.setShuffle(true);
        b.setSimilar(true); b.setSimilar(false);
        bool same = true;
        for (int i = 0; i < 30; i++) same = same && (a.next() == b.next());
        CHECK(same, "similar off matches plain shuffle");
    }

    g_context = "similar-previous";
    {
        milk::PresetCycle q(pack, 4);
        q.setShuffle(true);
        q.setSimilar(true);
        int p0 = q.current(); int p1 = q.next(); int p2 = q.next();
        CHECK(q.previous() == p1, "prev history 1");
        CHECK(q.previous() == p0, "prev history 2");
        (void)p2;
        milk::PresetCycle s2(pack, 4);
        s2.setSimilar(true);
        s2.setCurrent(3);
        int n1 = s2.next(); int n2 = s2.next();
        CHECK(s2.previous() == n1, "sequential similar prev walks history");
        (void)n2;
    }

    g_context = "other-group";
    {
        std::vector<std::string> fam = {"/p/Fractal/A/1.milk", "/p/Fractal/A/2.milk", "/p/Fractal/B/1.milk",
                                        "/p/Hypnotic/C/1.milk", "/p/Hypnotic/C/2.milk", "/p/Hypnotic/C/3.milk"};
        milk::PresetCycle q(fam, 1);
        CHECK(q.groupCount() == 2, "two groups");
        CHECK(q.groupOfPreset(0) == q.groupOfPreset(2), "Fractal folders share a group");
        CHECK(q.groupOfPreset(0) != q.groupOfPreset(3), "Hypnotic is another group");
        CHECK(q.groupOfPreset(99) == -1, "out of range group");
        for (int shuffle = 0; shuffle < 2; shuffle++) {
            milk::PresetCycle c(fam, 5);
            c.setShuffle(shuffle == 1);
            c.setCurrent(1);
            int n = c.nextInOtherGroup();
            CHECK(n >= 3 && c.current() == n, "jumps to Hypnotic");
            int back = c.nextInOtherGroup();
            CHECK(back >= 0 && back <= 2, "and back to Fractal");
        }
        milk::PresetCycle s(fam, 5);
        s.setCurrent(0);
        int h = s.nextInOtherGroup();
        s.setSimilar(true);
        bool stays = h >= 3;
        for (int i = 0; i < 2; i++) { int x = s.next(); stays = stays && x >= 3; }
        CHECK(stays, "similar stays in the new group until all shown");

        // Hypnotic all excluded: no other group usable, so a change within Fractal
        // instead of reloading the preset showing.
        milk::PresetCycle x(fam, 5);
        x.setExcluded({false, false, false, true, true, true});
        x.setCurrent(0);
        int same = x.nextInOtherGroup();
        CHECK(same >= 1 && same <= 2 && x.current() == same, "no other usable group: another Fractal preset");

        std::vector<std::string> one = {"/p/A/1.milk", "/p/A/2.milk", "/p/B/1.milk"};
        milk::PresetCycle a(one, 3), b(one, 3);
        CHECK(a.groupCount() == 1, "single group");
        CHECK(a.nextInOtherGroup() == b.next(), "single group behaves like next()");
        milk::PresetCycle e({}, 1);
        CHECK(e.nextInOtherGroup() == -1, "empty cycle");
    }

    g_context = "same-group";
    {
        // Three groups; Fractal has three subfolders, Hypnotic one, Solo a single preset.
        std::vector<std::string> fam = {
            "/p/Fractal/A/1.milk", "/p/Fractal/A/2.milk", "/p/Fractal/A/3.milk",   // 0-2
            "/p/Fractal/B/1.milk", "/p/Fractal/B/2.milk",                          // 3-4
            "/p/Fractal/C/1.milk",                                                 // 5
            "/p/Hypnotic/D/1.milk", "/p/Hypnotic/D/2.milk", "/p/Hypnotic/D/3.milk", // 6-8
            "/p/Solo/E/1.milk"};                                                   // 9
        auto groupOf = [](int i) { return i <= 5 ? 0 : i <= 8 ? 1 : 2; };
        auto folderOf = [](int i) { return i <= 2 ? 0 : i <= 4 ? 1 : i == 5 ? 2 : i <= 8 ? 3 : 4; };
        for (uint32_t seed = 1; seed <= 20; seed++) {
            milk::PresetCycle c(fam, seed);
            CHECK(c.groupCount() == 3, "three groups");
            c.setCurrent(0);
            int n = c.nextInSameGroup();
            CHECK(n >= 0 && groupOf(n) == 0 && folderOf(n) != 0 && c.current() == n,
                  "stays in the group, in another subfolder");
            // Every pick stays in Fractal, never repeats the current, and leaves the subfolder
            // while another subfolder still has unshown presets.
            int before = -1;
            for (int i = 0; i < 12; i++) {
                before = c.current();
                int x = c.nextInSameGroup();
                CHECK(x != before, "never the current");
                CHECK(groupOf(x) == 0, "never leaves the group");
            }
            CHECK(c.previous() == before, "Back returns to the preset before the last pick");
        }
        {
            // Other subfolders fully shown: another unshown preset of the current subfolder.
            milk::PresetCycle c(fam, 4);
            c.setCurrent(3);
            std::vector<bool> shown(fam.size(), false);
            shown[0] = shown[1] = shown[2] = shown[5] = true;   // A and C fully shown
            c.setShown(shown);
            int n = c.nextInSameGroup();
            CHECK(n == 4, "falls back to the same subfolder when the others are shown");
        }
        {
            // Back with shuffle and similar off: the VJ pick's history first, then alphabetical.
            milk::PresetCycle c(fam, 9);
            c.setCurrent(3);
            int p = c.nextInSameGroup();
            CHECK(p >= 0 && p != 3, "VJ pick");
            CHECK(c.previous() == 3, "Back returns to the preset before the VJ pick");
            CHECK(c.previous() == 2, "then steps alphabetically");
            milk::PresetCycle sh(fam, 9);
            sh.setShuffle(true);
            sh.setCurrent(0);
            sh.nextInSameGroup();
            CHECK(sh.previous() == 0, "Back with shuffle on");
        }
        {
            // Failed presets are skipped: only Fractal/C/1 is left outside subfolder A.
            milk::PresetCycle c(fam, 2);
            c.skipFailed(3);
            c.skipFailed(4);
            c.setCurrent(0);
            CHECK(c.nextInSameGroup() == 5, "skips failed presets");
        }
        {
            // A failed current only happens once everything failed (skipFailed and
            // setExcluded move off it): everything else failed returns the current,
            // everything failed returns -1.
            milk::PresetCycle c(fam, 5);
            c.setCurrent(0);
            for (int i = 1; i < (int)fam.size(); i++) c.skipFailed(i);
            CHECK(c.current() == 0, "only preset 0 left");
            CHECK(c.nextInSameGroup() == 0, "everything else failed: stays on the current");
            CHECK(c.skipFailed(0) == -1 && c.current() == 0, "current failed too");
            CHECK(c.nextInSameGroup() == -1, "everything failed, the current included: -1");
        }
        {
            // One subfolder in the group: another preset of that subfolder.
            for (uint32_t seed = 1; seed <= 10; seed++) {
                milk::PresetCycle c(fam, seed);
                c.setCurrent(6);
                int n = c.nextInSameGroup();
                CHECK(n == 7 || n == 8, "single-subfolder group: same subfolder");
            }
        }
        {
            // One preset in the group: any other preset.
            milk::PresetCycle c(fam, 3);
            c.setCurrent(9);
            int n = c.nextInSameGroup();
            CHECK(n >= 0 && n != 9, "single-preset group: another preset");
        }
        {
            // Everything shown: a new run, still in the group.
            milk::PresetCycle c(fam, 6);
            c.setCurrent(0);
            c.setShown(std::vector<bool>(fam.size(), true));
            int n = c.nextInSameGroup();
            CHECK(n >= 1 && n <= 5 && folderOf(n) != 0, "new run: another subfolder of the group");
        }
        {
            milk::PresetCycle one({"/p/A/1.milk"}, 1);
            CHECK(one.nextInSameGroup() == 0, "only preset: stays");
            milk::PresetCycle e({}, 1);
            CHECK(e.nextInSameGroup() == -1, "empty cycle");
        }
    }
    TEST_MAIN_END();
}
