#include "TestHarness.h"
#include "../src/Core/MapCacheCore.h"
#include <string>

static vj::TrackMap mapWithBpm(double bpm) {
    vj::TrackMap m;
    m.bpm = bpm;
    return m;
}

int main() {
    g_context = "put-find";
    {
        vj::MapCache cache;
        CHECK(cache.find("a|0") == nullptr, "empty cache misses");
        cache.put("a|0", mapWithBpm(128));
        const vj::TrackMap *m = cache.find("a|0");
        CHECK(m != nullptr && m->bpm == 128, "put then find returns the map");
        CHECK(cache.find("a|1") == nullptr, "other subsong misses");
        cache.put("a|0", mapWithBpm(130));
        m = cache.find("a|0");
        CHECK(m != nullptr && m->bpm == 130, "put replaces an existing key");
    }

    g_context = "lru";
    {
        vj::MapCache cache(2);
        cache.put("a|0", mapWithBpm(1));
        cache.put("b|0", mapWithBpm(2));
        CHECK(cache.find("a|0") != nullptr, "a present");   // a is now the most recent
        cache.put("c|0", mapWithBpm(3));
        CHECK(cache.find("b|0") == nullptr, "least recently used dropped");
        CHECK(cache.find("a|0") != nullptr, "recently found kept");
        CHECK(cache.find("c|0") != nullptr, "newest kept");
        cache.put("a|0", mapWithBpm(4));                     // replace marks recent
        cache.put("d|0", mapWithBpm(5));
        CHECK(cache.find("c|0") == nullptr, "replace counts as use");
        const vj::TrackMap *a = cache.find("a|0");
        CHECK(a != nullptr && a->bpm == 4, "replaced value kept");
    }

    g_context = "capacity-zero";
    {
        vj::MapCache cache(0);
        cache.put("a|0", mapWithBpm(1));
        CHECK(cache.find("a|0") != nullptr, "capacity clamps to at least one");
    }

    g_context = "generations";   // Review Focus 3
    {
        vj::MapCache cache;
        CHECK(!cache.acceptResult(0, "a|0"), "nothing requested yet");
        uint64_t g1 = cache.beginRequest("a|0");
        uint64_t g2 = cache.beginRequest("b|0");
        CHECK(g2 != g1, "new generation");
        CHECK(!cache.acceptResult(g1, "a|0"), "superseded track rejected");
        CHECK(cache.acceptResult(g2, "b|0"), "latest wanted track accepted");
        CHECK(!cache.acceptResult(g2, "a|0"), "latest generation, wrong key rejected");
        uint64_t g3 = cache.beginRequest("a|0");
        CHECK(!cache.acceptResult(g1, "a|0"), "old generation of the same key still rejected");
        CHECK(!cache.acceptResult(g2, "b|0"), "previous request rejected");
        CHECK(cache.acceptResult(g3, "a|0"), "new request for the same key accepted");
    }

    TEST_MAIN_END();
}
