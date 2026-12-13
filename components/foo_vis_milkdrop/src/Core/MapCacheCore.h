//
//  MapCacheCore.h
//  foo_vis_milkdrop
//
//  Least-recently-used cache of track maps and the request generations that
//  keep a finished analysis from being applied to a different track. Pure C++
//  (no SDK, no AppKit). Key format: path + "|" + subsong. Not thread-safe:
//  the owner uses it from one thread (the main thread).
//

#pragma once

#include "TrackAnalysisCore.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <list>
#include <string>
#include <unordered_map>
#include <utility>

namespace vj {

constexpr size_t kMapCacheCapacity = 50;

class MapCache {
public:
    explicit MapCache(size_t capacity = kMapCacheCapacity) : m_capacity(std::max<size_t>(1, capacity)) {}

    // The cached map for `key`, marked most recent; null when absent. Valid
    // until the next put.
    const TrackMap *find(const std::string &key) {
        auto it = m_index.find(key);
        if (it == m_index.end()) return nullptr;
        m_entries.splice(m_entries.begin(), m_entries, it->second);
        return &it->second->second;
    }

    // Stores (or replaces) the map for `key` as most recent; drops the least
    // recently used entry beyond capacity.
    void put(const std::string &key, TrackMap map) {
        auto it = m_index.find(key);
        if (it != m_index.end()) {
            it->second->second = std::move(map);
            m_entries.splice(m_entries.begin(), m_entries, it->second);
            return;
        }
        m_entries.emplace_front(key, std::move(map));
        m_index[key] = m_entries.begin();
        while (m_entries.size() > m_capacity) {
            m_index.erase(m_entries.back().first);
            m_entries.pop_back();
        }
    }

    // A new generation; `key` becomes the wanted track and every earlier
    // generation is stale.
    uint64_t beginRequest(const std::string &key) {
        m_wantedKey = key;
        return ++m_generation;
    }

    // True only for the latest generation of the wanted key.
    bool acceptResult(uint64_t generation, const std::string &key) const {
        return m_generation != 0 && generation == m_generation && key == m_wantedKey;
    }

    size_t size() const { return m_entries.size(); }

private:
    using Entry = std::pair<std::string, TrackMap>;
    size_t m_capacity;
    std::list<Entry> m_entries;   // most recent first
    std::unordered_map<std::string, std::list<Entry>::iterator> m_index;
    uint64_t m_generation = 0;
    std::string m_wantedKey;
};

} // namespace vj
