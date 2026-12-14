#include "TestHarness.h"
#include "../src/Core/DropMarksCore.h"

int main() {
    using namespace milk;
    g_context = "format";
    CHECK(formatMmSs(384.4) == "6:24", "6:24");
    CHECK(formatMmSs(5) == "0:05", "0:05");
    CHECK(formatMmSs(-3) == "0:00", "negative clamps");
    CHECK(formatMmSs(3600 + 61) == "61:01", "minutes past an hour");
    CHECK(formatMarkLine("/a b/c.mp3", 0, 27.5) == "/a b/c.mp3\t0\t27.500", "line");
    CHECK(markPathOk("/a b/c.mp3"), "spaces ok");
    CHECK(!markPathOk("/a\tb"), "tab rejected");
    CHECK(!markPathOk("/a\nb"), "newline rejected");
    CHECK(!markPathOk(""), "empty rejected");

    g_context = "parse";
    Mark m;
    CHECK(parseMarkLine("/a b/c.mp3\t2\t27.500", m), "parses");
    CHECK(m.path == "/a b/c.mp3" && m.subsong == 2 && m.seconds > 27.49 && m.seconds < 27.51, "fields");
    CHECK(parseMarkLine("/a\t0\t1.0\r", m), "CR tolerated");
    CHECK(!parseMarkLine("", m), "empty");
    CHECK(!parseMarkLine("/a\t0", m), "two fields");
    CHECK(!parseMarkLine("/a\tx\t1.0", m), "bad subsong");
    CHECK(!parseMarkLine("/a\t0\tabc", m), "bad seconds");
    CHECK(!parseMarkLine("/a\t0\t-1", m), "negative seconds");

    g_context = "match";
    MarkMatch r = matchMarks({27.5, 288.0, 500.0}, {26.0, 100.0, 290.0}, 4.0);
    CHECK_EQ(r.hits, 2, "two hits");
    CHECK_EQ(r.misses, 1, "one miss");
    CHECK_EQ(r.extraDrops, 1, "one extra drop");
    CHECK(r.markDrop[0] == 0 && r.markDrop[1] == 2 && r.markDrop[2] == -1, "mapping");
    r = matchMarks({}, {1, 2}, 4.0);
    CHECK_EQ(r.extraDrops, 2, "no marks: all extra");
    r = matchMarks({10}, {}, 4.0);
    CHECK_EQ(r.misses, 1, "no drops: miss");
    r = matchMarks({10, 11}, {10.5}, 4.0);
    CHECK_EQ(r.hits, 2, "two marks may share a drop");
    CHECK_EQ(r.extraDrops, 0, "drop is marked");
    g_context = "boundaries";
    CHECK(stripFileScheme("file:///Users/a b/c.mp3") == "/Users/a b/c.mp3", "strips scheme");
    CHECK(stripFileScheme("/Users/a.mp3") == "/Users/a.mp3", "native unchanged");
    CHECK(stripFileScheme("") == "", "empty unchanged");
    CHECK(stripFileScheme("http://x/y") == "http://x/y", "other scheme unchanged");
    r = matchMarks({14.0}, {10.0}, 4.0);
    CHECK_EQ(r.hits, 1, "exactly one bar hits");
    r = matchMarks({14.01}, {10.0}, 4.0);
    CHECK_EQ(r.misses, 1, "just over one bar misses");
    r = matchMarks({12.0}, {10.0, 13.0}, 4.0);
    CHECK(r.markDrop[0] == 1, "nearest of two drops");
    CHECK_EQ(r.extraDrops, 1, "other drop is extra");
    r = matchMarks({12.0}, {10.0, 14.0}, 4.0);
    CHECK(r.markDrop[0] == 1, "tie goes to the later drop");
    TEST_MAIN_END();
}
