//
//  UpNextCore.h
//  Pure (SDK-free) decision logic for the "Up Next" / Now Playing playlist.
//  Header-only; unit tested by shared/Tests/UpNextCoreTests.cpp.
//
#pragma once

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace upnext {

inline constexpr const char* kNowPlayingName = "Now Playing";

enum class Action { PlayNext, AddToQueue };

struct PlaybackState {
    bool playing = false;               // playing or paused
    bool playingFromNowPlaying = false;
    size_t playingIndex = 0;            // index in the playing playlist (valid if playing && playingIndexKnown)
    bool playingIndexKnown = true;      // false: playing, but position in its playlist could not be resolved
    size_t playingPlaylist = static_cast<size_t>(-1); // playing playlist index (SDK-side bookkeeping)
    size_t playingPlaylistCount = 0;    // item count of the playing playlist
    size_t nowPlayingCount = 0;
    std::optional<size_t> nowPlayingFocus; // used when stopped
    bool shuffle = false;
};

struct EditPlan {
    bool copyRemainder = false;          // replace NP with playing playlist [copyFrom, end)
    size_t copyFrom = 0;
    bool switchPlayingToNowPlaying = false;
    bool useFoobarQueue = false;         // PlayNext under shuffle
    size_t insertAt = 0;                 // NP index after any copy
    bool focusFirstInserted = false;     // stopped: the inserted items are what Play starts next
};

inline EditPlan planEdit(Action action, const PlaybackState& s) {
    EditPlan p;
    const bool next = (action == Action::PlayNext);

    if (!s.playing) {
        p.insertAt = next ? (s.nowPlayingFocus ? *s.nowPlayingFocus + 1 : 0)
                          : s.nowPlayingCount;
        p.insertAt = std::min(p.insertAt, s.nowPlayingCount);
        p.focusFirstInserted = true;
        return p;
    }

    if (s.playingFromNowPlaying) {
        if (next) {
            // Unknown position: never follow user focus while playing; go to the front.
            p.insertAt = s.playingIndexKnown ? std::min(s.playingIndex + 1, s.nowPlayingCount) : 0;
            p.useFoobarQueue = s.shuffle;
        } else {
            p.insertAt = s.nowPlayingCount;
        }
        return p;
    }

    // Playing from some other playlist: NP becomes the remainder of it.
    p.copyRemainder = true;
    p.copyFrom = s.playingIndex;
    p.switchPlayingToNowPlaying = true;
    const size_t remainder = s.playingPlaylistCount > s.playingIndex
                                 ? s.playingPlaylistCount - s.playingIndex : 0;
    if (next) {
        p.insertAt = std::min<size_t>(1, remainder);
        p.useFoobarQueue = s.shuffle;
    } else {
        p.insertAt = remainder;
    }
    return p;
}

namespace detail {
inline std::string lower(std::string_view v) {
    std::string r(v);
    for (auto& c : r) c = (char)std::tolower((unsigned char)c);
    return r;
}
inline std::string trim(std::string_view v) {
    size_t b = 0, e = v.size();
    while (b < e && std::isspace((unsigned char)v[b])) b++;
    while (e > b && std::isspace((unsigned char)v[e - 1])) e--;
    return std::string(v.substr(b, e - b));
}
} // namespace detail

inline bool isShuffleOrderName(std::string_view name) {
    std::string l = detail::lower(name);
    return l.find("shuffle") != std::string::npos || l.find("random") != std::string::npos;
}

// Picks the playing index: the SDK's location wins, else the index found by
// handle lookup, else unknown (nullopt).
inline std::optional<size_t> resolvePlayingIndex(bool locationKnown, size_t locationIndex,
                                                 std::optional<size_t> foundIndex) {
    if (locationKnown) return locationIndex;
    return foundIndex;
}

struct UpNextSections { bool showCurrent; size_t nextFrom; size_t nextCount; };

inline UpNextSections buildSections(bool playing, size_t playingIndex, size_t playlistCount) {
    if (!playing) return {false, 0, playlistCount};
    const size_t from = playingIndex + 1;
    return {true, from, playlistCount > from ? playlistCount - from : 0};
}

// Transient bar feedback after Play Next / Add to Queue added `count` tracks.
inline std::string addedFeedbackText(size_t count, bool playNext) {
    const std::string n = std::to_string(count);
    const char* noun = count == 1 ? " track" : " tracks";
    return playNext ? "Playing " + n + noun + " next"
                    : "Added " + n + noun + " to queue";
}

// Item Play starts from when stopped: Now Playing's focus, else the first item.
// nullopt when Now Playing is empty.
inline std::optional<size_t> stoppedStartIndex(size_t nowPlayingCount, std::optional<size_t> focus) {
    if (nowPlayingCount == 0) return std::nullopt;
    if (focus && *focus < nowPlayingCount) return *focus;
    return size_t(0);
}

// ---- Queue restore after a queue-flushing play ----
inline constexpr size_t kNoIndex = static_cast<size_t>(-1);

// A playback-queue entry captured before the play. locationValid: at restore
// time (playlist, item) still holds the same handle (else re-add by handle).
struct SavedQueueEntry {
    size_t playlist = kNoIndex;
    size_t item = kNoIndex;
    uintptr_t handle = 0;
    bool locationValid = false;
};

// An entry in the live queue at restore time (playlist == kNoIndex: by handle).
struct LiveQueueEntry {
    size_t playlist = kNoIndex;
    size_t item = kNoIndex;
    uintptr_t handle = 0;
};

struct QueueRestoreOp {
    size_t savedIndex;   // index into the saved list
    bool byLocation;     // re-add as (playlist, item), else by handle
};

// Decides which saved entries to re-add, in order:
//  - the FIRST saved entry whose valid location equals the started
//    (playlist, item) is skipped (foobar consumes a queued item it plays);
//  - entries still present in the live queue are skipped (the default action
//    did not flush, or flushed later): a by-location entry matches a live
//    entry with the same playlist + item, a by-handle entry matches a live
//    entry with the same handle. Each live entry matches at most once.
inline std::vector<QueueRestoreOp> planQueueRestore(const std::vector<SavedQueueEntry>& saved,
                                                    size_t startedPlaylist, size_t startedItem,
                                                    const std::vector<LiveQueueEntry>& live) {
    std::vector<QueueRestoreOp> ops;
    std::vector<bool> liveUsed(live.size(), false);
    bool startedSkipped = false;
    for (size_t i = 0; i < saved.size(); ++i) {
        const SavedQueueEntry& e = saved[i];
        const bool byLocation = e.locationValid && e.playlist != kNoIndex;
        if (byLocation && !startedSkipped && startedPlaylist != kNoIndex &&
            e.playlist == startedPlaylist && e.item == startedItem) {
            startedSkipped = true;
            continue;
        }
        bool present = false;
        for (size_t j = 0; j < live.size(); ++j) {
            if (liveUsed[j]) continue;
            const LiveQueueEntry& l = live[j];
            const bool match = byLocation ? (l.playlist == e.playlist && l.item == e.item)
                                          : (e.handle != 0 && l.handle == e.handle);
            if (match) { liveUsed[j] = true; present = true; break; }
        }
        if (present) continue;
        if (!byLocation && e.handle == 0) continue;   // nothing to re-add
        ops.push_back({i, byLocation});
    }
    return ops;
}

// ---- Resume after restart ----
// Pure planning + text codec for restoring playback (track, position, queue)
// after foobar2000 restarts. The SDK glue gathers a ResumeSnapshot and
// executes the ResumePlan.

struct ResumeTrack {
    std::string path;
    uint32_t subsong = 0;
    std::string playlist;        // "" = no playlist location
    size_t item = kNoIndex;      // index in `playlist` when saved
};
struct ResumeState {
    bool hasPlaying = false;
    ResumeTrack playing;
    double position = 0;         // seconds into `playing`
    std::string continuation;    // playlist playing at save time, "" = none
    std::vector<ResumeTrack> queue;  // foobar playback queue, in order
};
struct ResumePlaylist {          // a playlist the state names, as it is now
    std::string name;
    size_t index = kNoIndex;     // foobar playlist index
    std::vector<std::pair<std::string, uint32_t>> items;  // path, subsong
};
struct ResumeSnapshot {
    std::vector<ResumePlaylist> playlists;  // only those referencedPlaylistNames() returned and that exist
    size_t liveQueueCount = 0;
    bool playbackActive = false;
};
enum class ResumeStart { None, AtLocation, FromQueue };
struct ResumeQueueOp {
    size_t entry;                // index into state.queue; kNoIndex = state.playing
    bool byLocation;
    size_t playlist = kNoIndex;  // foobar indices, when byLocation
    size_t item = kNoIndex;
};
struct ResumePlan {
    ResumeStart start = ResumeStart::None;
    size_t startPlaylist = kNoIndex, startItem = kNoIndex;  // AtLocation only
    size_t continuePlaylist = kNoIndex;
    double seekTo = 0;
    std::vector<ResumeQueueOp> queue;  // to add, in order
};

inline std::vector<std::string> referencedPlaylistNames(const ResumeState& s) {
    std::vector<std::string> out;
    auto add = [&](const std::string& n) {
        if (n.empty() || std::find(out.begin(), out.end(), n) != out.end()) return;
        out.push_back(n);
    };
    if (s.hasPlaying) add(s.playing.playlist);
    add(s.continuation);
    for (const auto& q : s.queue) add(q.playlist);
    return out;
}

namespace detail {
inline const ResumePlaylist* findResumePlaylist(const ResumeSnapshot& snap, const std::string& name) {
    if (name.empty()) return nullptr;
    for (const auto& p : snap.playlists) if (p.name == name) return &p;
    return nullptr;
}
// Saved index if it still holds the same track, else first match, else none.
inline std::optional<std::pair<size_t, size_t>> locateResumeTrack(const ResumeSnapshot& snap, const ResumeTrack& t) {
    const ResumePlaylist* pl = findResumePlaylist(snap, t.playlist);
    if (!pl) return std::nullopt;
    auto same = [&](size_t i) { return pl->items[i].first == t.path && pl->items[i].second == t.subsong; };
    if (t.item != kNoIndex && t.item < pl->items.size() && same(t.item)) return std::make_pair(pl->index, t.item);
    for (size_t i = 0; i < pl->items.size(); ++i)
        if (same(i)) return std::make_pair(pl->index, i);
    return std::nullopt;
}
} // namespace detail

inline ResumePlan planResume(const ResumeState& s, const ResumeSnapshot& snap) {
    ResumePlan plan;
    if (snap.playbackActive || snap.liveQueueCount > 0) return plan;

    std::optional<std::pair<size_t, size_t>> at;
    if (s.hasPlaying) {
        at = detail::locateResumeTrack(snap, s.playing);
        if (at) {
            plan.start = ResumeStart::AtLocation;
            plan.startPlaylist = at->first;
            plan.startItem = at->second;
        } else {
            plan.start = ResumeStart::FromQueue;
            plan.queue.push_back({kNoIndex, false});
        }
        const ResumePlaylist* cont = detail::findResumePlaylist(snap, s.continuation);
        plan.continuePlaylist = cont ? cont->index : plan.startPlaylist;
        if (s.position > 0.5) plan.seekTo = s.position;
    }
    for (size_t i = 0; i < s.queue.size(); ++i) {
        auto loc = detail::locateResumeTrack(snap, s.queue[i]);
        ResumeQueueOp op{i, loc.has_value()};
        if (loc) { op.playlist = loc->first; op.item = loc->second; }
        plan.queue.push_back(op);
    }
    return plan;
}

namespace detail {
inline std::string escResume(const std::string& s) {
    std::string o;
    for (char c : s) {
        if (c == '\\') o += "\\\\";
        else if (c == '\t') o += "\\t";
        else if (c == '\n') o += "\\n";
        else o += c;
    }
    return o;
}
inline std::optional<std::string> unescResume(std::string_view s) {
    std::string o;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] != '\\') { o += s[i]; continue; }
        if (++i >= s.size()) return std::nullopt;
        if (s[i] == '\\') o += '\\';
        else if (s[i] == 't') o += '\t';
        else if (s[i] == 'n') o += '\n';
        else return std::nullopt;
    }
    return o;
}
inline std::string idxResume(size_t i) { return i == kNoIndex ? "-" : std::to_string(i); }
inline std::string trackResume(const char* tag, const ResumeTrack& t) {
    return std::string(tag) + "\t" + escResume(t.path) + "\t" + std::to_string(t.subsong) + "\t" +
           escResume(t.playlist) + "\t" + idxResume(t.item) + "\n";
}
inline std::vector<std::string_view> splitResume(std::string_view s, char sep) {
    std::vector<std::string_view> out;
    size_t start = 0;
    for (;;) {
        size_t p = s.find(sep, start);
        if (p == std::string_view::npos) { out.push_back(s.substr(start)); break; }
        out.push_back(s.substr(start, p - start));
        start = p + 1;
    }
    return out;
}
inline std::optional<uint64_t> numResume(std::string_view s) {
    if (s.empty() || s.size() > 18) return std::nullopt;
    uint64_t v = 0;
    for (char c : s) { if (c < '0' || c > '9') return std::nullopt; v = v * 10 + (c - '0'); }
    return v;
}
inline std::optional<ResumeTrack> parseTrackResume(const std::vector<std::string_view>& f) {
    if (f.size() != 5) return std::nullopt;
    auto path = unescResume(f[1]); auto pl = unescResume(f[3]); auto sub = numResume(f[2]);
    if (!path || !pl || !sub || *sub > 0xFFFFFFFFull) return std::nullopt;
    ResumeTrack t; t.path = *path; t.subsong = (uint32_t)*sub; t.playlist = *pl;
    if (f[4] != "-") {
        auto it = numResume(f[4]);
        if (!it) return std::nullopt;
        t.item = (size_t)*it;
    }
    return t;
}
} // namespace detail

// Format: "resume v1" line, then tab-separated records (playing / pos / cont /
// queue), then "end". Strings escape backslash, tab and newline; no index is "-".
inline std::string encodeResumeState(const ResumeState& s) {
    std::string o = "resume v1\n";
    if (s.hasPlaying) o += detail::trackResume("playing", s.playing);
    double pos = (std::isfinite(s.position) && s.position > 0) ? s.position : 0;
    pos = std::min(pos, 1e12);
    o += "pos\t" + std::to_string((long long)(pos * 1000.0 + 0.5)) + "\n";
    o += "cont\t" + detail::escResume(s.continuation) + "\n";
    for (const auto& q : s.queue) o += detail::trackResume("queue", q);
    o += "end\n";
    return o;
}

inline std::optional<ResumeState> decodeResumeState(std::string_view text) {
    auto lines = detail::splitResume(text, '\n');
    if (lines.empty() || lines[0] != "resume v1") return std::nullopt;
    ResumeState s;
    bool ended = false;
    for (size_t i = 1; i < lines.size(); ++i) {
        std::string_view line = lines[i];
        if (ended) { if (line.empty() && i + 1 == lines.size()) break; return std::nullopt; }
        if (line == "end") { ended = true; continue; }
        auto f = detail::splitResume(line, '\t');
        if (f[0] == "playing") {
            auto t = detail::parseTrackResume(f);
            if (!t) return std::nullopt;
            s.hasPlaying = true; s.playing = *t;
        } else if (f[0] == "queue") {
            auto t = detail::parseTrackResume(f);
            if (!t) return std::nullopt;
            s.queue.push_back(*t);
        } else if (f[0] == "pos" && f.size() == 2) {
            auto ms = detail::numResume(f[1]);
            if (!ms) return std::nullopt;
            s.position = (double)*ms / 1000.0;
        } else if (f[0] == "cont" && f.size() == 2) {
            auto c = detail::unescResume(f[1]);
            if (!c) return std::nullopt;
            s.continuation = *c;
        } else {
            return std::nullopt;
        }
    }
    if (!ended) return std::nullopt;
    return s;
}

// Converts Queue Manager's saved state (newline-separated paths, playing
// index into them, centiseconds) so an upgrade keeps the user's queue.
inline std::optional<ResumeState> resumeStateFromQueueManager(std::string_view paths, int64_t playingIndex,
    int64_t positionCentis, std::string_view playingPlaylist, int64_t playingPlaylistItem,
    std::string_view continuation) {
    std::vector<std::string> list;
    for (auto line : detail::splitResume(paths, '\n'))
        if (!line.empty()) list.emplace_back(line);
    if (list.empty()) return std::nullopt;

    ResumeState s;
    size_t playIdx = kNoIndex;
    if (playingIndex >= 0 && (uint64_t)playingIndex < list.size()) playIdx = (size_t)playingIndex;
    for (size_t i = 0; i < list.size(); ++i) {
        if (i == playIdx) {
            s.hasPlaying = true;
            s.playing.path = list[i];
            s.playing.playlist = std::string(playingPlaylist);
            s.playing.item = playingPlaylistItem >= 0 ? (size_t)playingPlaylistItem : kNoIndex;
            s.position = (double)positionCentis / 100.0;
            s.continuation = std::string(continuation);
        } else {
            ResumeTrack t; t.path = list[i];
            s.queue.push_back(std::move(t));
        }
    }
    return s;
}

// Items foobar2000 already adds to its own context menu that our Up Next
// entries replace.
inline bool isDuplicateFoobarMenuItem(std::string_view name) {
    std::string l = detail::lower(detail::trim(name));
    return l == "play" || l == "add to playback queue";
}

} // namespace upnext
