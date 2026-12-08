#import "PVResume.h"
#import <Foundation/Foundation.h>
#include "../../../../shared/UpNextCore.h"
#include <chrono>
#include <string>

// Resume after restart. All state is main-thread-only: foobar2000 delivers
// play_callback_static, playback_queue_callback and initquit on the main thread.

namespace {

const char* const kStateKey = "foo_jl_playvanced.resume_state";

// Queue Manager's keys (read once when PlayVanced has no state of its own, then cleared).
const char* const kLegacyPaths = "foo_jl_queue_manager.saved_queue_paths";
const char* const kLegacyPlayingIndex = "foo_jl_queue_manager.saved_playing_index";
const char* const kLegacyPosition = "foo_jl_queue_manager.saved_playback_position";
const char* const kLegacyPlaylist = "foo_jl_queue_manager.saved_playing_playlist";
const char* const kLegacyPlaylistItem = "foo_jl_queue_manager.saved_playing_playlist_item";
const char* const kLegacyContinuation = "foo_jl_queue_manager.saved_continuation_playlist";

// Queue Manager's ui_element GUID.
const GUID kQueueManagerGuid = {0x0d93e6fe, 0x9dc3, 0x4339, {0x9b, 0xbf, 0x53, 0x2d, 0xa3, 0x5d, 0x4e, 0xc5}};

const double kSaveDelaySeconds = 2.0;
const double kPeriodicSaveSeconds = 15.0;

enum class Gate { Unknown, Active, QueueManager };
Gate g_gate = Gate::Unknown;
bool g_restored = false;    // saves wait for the restore, so they never overwrite the saved state first
bool g_quit = false;        // after on_quit nothing is saved
uint64_t g_saveGeneration = 0;
double g_lastSave = 0;      // monotonic seconds

// Last known playing track: kept across a shutdown stop, which comes before on_quit.
bool g_haveLast = false;
upnext::ResumeTrack g_lastTrack;
double g_lastPosition = 0;
std::string g_lastContinuation;
bool g_shutdownStopped = false;

// Restored track waiting to open, then seek to `position`.
bool g_pendingSeek = false;
upnext::ResumeTrack g_pendingTrack;
double g_pendingPosition = 0;

double monotonicNow() {
    using namespace std::chrono;
    return duration<double>(steady_clock::now().time_since_epoch()).count();
}

bool queueManagerInstalled() {
    try {
        for (auto e : ui_element_mac::enumerate()) {
            if (e->get_guid() == kQueueManagerGuid) return true;
        }
    } catch (...) {}
    return false;
}

// True when PlayVanced handles resume (Queue Manager is not installed).
bool active() {
    NSCAssert(NSThread.isMainThread, @"PVResume is main-thread-only");
    if (g_gate == Gate::Unknown) g_gate = queueManagerInstalled() ? Gate::QueueManager : Gate::Active;
    return g_gate == Gate::Active;
}

std::string playlistName(const playlist_manager::ptr& pm, t_size index) {
    pfc::string8 name;
    if (index == SIZE_MAX || !pm->playlist_get_name(index, name)) return {};
    return name.c_str();
}

upnext::ResumeTrack trackFromHandle(const metadb_handle_ptr& h) {
    upnext::ResumeTrack t;
    const playable_location& loc = h->get_location();
    t.path = loc.get_path();
    t.subsong = loc.get_subsong();
    return t;
}

bool sameTrack(const metadb_handle_ptr& h, const upnext::ResumeTrack& t) {
    if (h.is_empty()) return false;
    const playable_location& loc = h->get_location();
    return t.path == loc.get_path() && t.subsong == loc.get_subsong();
}

// Refreshes the cached playing track from live playback. False when nothing is playing.
bool captureLivePlaying() {
    try {
        auto pc = playback_control::get();
        metadb_handle_ptr h;
        if (!pc->get_now_playing(h) || h.is_empty()) return false;
        auto pm = playlist_manager::get();
        upnext::ResumeTrack t = trackFromHandle(h);
        t_size pl = SIZE_MAX, item = SIZE_MAX;
        if (pm->get_playing_item_location(&pl, &item)) {
            t.playlist = playlistName(pm, pl);
            if (!t.playlist.empty()) t.item = item;
        }
        g_lastTrack = t;
        g_lastPosition = pc->playback_get_position();
        g_lastContinuation = playlistName(pm, pm->get_playing_playlist());
        g_haveLast = true;
        return true;
    } catch (...) {}
    return false;
}

void saveNow() {
    if (!active() || g_quit || !g_restored) return;
    try {
        upnext::ResumeState s;
        if (captureLivePlaying() || (g_shutdownStopped && g_haveLast)) {
            s.hasPlaying = true;
            s.playing = g_lastTrack;
            s.position = g_lastPosition;
            s.continuation = g_lastContinuation;
        } else if (g_pendingSeek) {
            // Quit while the restored (streamed) track was still opening: keep what was restored.
            s.hasPlaying = true;
            s.playing = g_pendingTrack;
            s.position = g_pendingPosition;
            try {
                auto pm = playlist_manager::get();
                s.continuation = playlistName(pm, pm->get_playing_playlist());
            } catch (...) {}
        }

        auto pm = playlist_manager::get();
        pfc::list_t<t_playback_queue_item> contents;
        pm->queue_get_contents(contents);
        for (t_size i = 0; i < contents.get_count(); ++i) {
            const t_playback_queue_item& q = contents[i];
            if (q.m_handle.is_empty()) continue;
            upnext::ResumeTrack t = trackFromHandle(q.m_handle);
            if (q.m_playlist != SIZE_MAX && q.m_item != SIZE_MAX) {
                t.playlist = playlistName(pm, q.m_playlist);
                if (!t.playlist.empty()) t.item = q.m_item;
            }
            s.queue.push_back(std::move(t));
        }

        fb2k::configStore::get()->setConfigString(kStateKey, upnext::encodeResumeState(s).c_str());
        g_lastSave = monotonicNow();
    } catch (...) {
        console::error("[PlayVanced] Failed to save playback state for resume");
    }
}

void scheduleSave() {
    if (!active() || g_quit) return;
    const uint64_t generation = ++g_saveGeneration;
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(kSaveDelaySeconds * NSEC_PER_SEC)),
                   dispatch_get_main_queue(), ^{
        if (generation == g_saveGeneration) saveNow();
    });
}

std::optional<upnext::ResumeState> loadState() {
    auto store = fb2k::configStore::get();
    if (auto s = upnext::decodeResumeState(store->getConfigString(kStateKey, "")->c_str())) return s;

    std::string paths = store->getConfigString(kLegacyPaths, "")->c_str();
    if (paths.empty()) return std::nullopt;
    auto legacy = upnext::resumeStateFromQueueManager(
        paths, store->getConfigInt(kLegacyPlayingIndex, -1), store->getConfigInt(kLegacyPosition, 0),
        store->getConfigString(kLegacyPlaylist, "")->c_str(), store->getConfigInt(kLegacyPlaylistItem, -1),
        store->getConfigString(kLegacyContinuation, "")->c_str());
    if (legacy) {
        store->setConfigString(kLegacyPaths, "");
        store->setConfigInt(kLegacyPlayingIndex, -1);
        store->setConfigInt(kLegacyPosition, 0);
        store->setConfigString(kLegacyPlaylist, "");
        store->setConfigInt(kLegacyPlaylistItem, -1);
        store->setConfigString(kLegacyContinuation, "");
    }
    return legacy;
}

upnext::ResumeSnapshot takeSnapshot(const upnext::ResumeState& state) {
    upnext::ResumeSnapshot snap;
    auto pm = playlist_manager::get();
    for (const std::string& name : upnext::referencedPlaylistNames(state)) {
        const t_size index = pm->find_playlist(name.c_str());
        if (index == SIZE_MAX) continue;
        upnext::ResumePlaylist pl;
        pl.name = name;
        pl.index = index;
        metadb_handle_list items;
        pm->playlist_get_all_items(index, items);
        pl.items.reserve(items.get_count());
        for (t_size i = 0; i < items.get_count(); ++i) {
            if (items[i].is_empty()) { pl.items.emplace_back(std::string(), 0); continue; }
            const playable_location& loc = items[i]->get_location();
            pl.items.emplace_back(loc.get_path(), loc.get_subsong());
        }
        snap.playlists.push_back(std::move(pl));
    }
    snap.liveQueueCount = pm->queue_get_count();
    snap.playbackActive = playback_control::get()->is_playing();
    return snap;
}

void addQueueOps(const upnext::ResumeState& state, const upnext::ResumePlan& plan) {
    auto pm = playlist_manager::get();
    auto db = metadb::get();
    for (const upnext::ResumeQueueOp& op : plan.queue) {
        try {
            if (op.byLocation) {
                pm->queue_add_item_playlist(op.playlist, op.item);
            } else {
                const upnext::ResumeTrack& t = op.entry == upnext::kNoIndex ? state.playing : state.queue[op.entry];
                metadb_handle_ptr h = db->handle_create(t.path.c_str(), t.subsong);
                if (h.is_valid()) pm->queue_add_item(h);
            }
        } catch (...) {}
    }
}

void applyPlan(const upnext::ResumeState& state, const upnext::ResumePlan& plan) {
    if (plan.seekTo > 0) {
        g_pendingSeek = true;
        g_pendingTrack = state.playing;
        g_pendingPosition = plan.seekTo;
    }
    auto pm = playlist_manager::get();
    auto pc = playback_control::get();
    const t_size plCount = pm->get_playlist_count();

    if (plan.start == upnext::ResumeStart::AtLocation) {
        // No SDK call starts a playlist item paused without activating its playlist:
        // same sequence as Queue Manager, then the previous page is given back.
        const t_size startPlaylist = plan.startPlaylist, continuePlaylist = plan.continuePlaylist;
        const t_size previousActive = pm->get_active_playlist();
        pm->set_playing_playlist(startPlaylist);
        if (previousActive != startPlaylist) pm->set_active_playlist(startPlaylist);
        pm->playlist_set_focus_item(startPlaylist, plan.startItem);
        pc->start(playback_control::track_command_settrack, true);
        addQueueOps(state, plan);
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(200 * NSEC_PER_MSEC)),
                       dispatch_get_main_queue(), ^{
            try {
                auto pm2 = playlist_manager::get();
                const t_size count = pm2->get_playlist_count();
                if (previousActive != SIZE_MAX && previousActive != startPlaylist && previousActive < count)
                    pm2->set_active_playlist(previousActive);
                if (continuePlaylist != upnext::kNoIndex && continuePlaylist != startPlaylist &&
                    continuePlaylist < count)
                    pm2->set_playing_playlist(continuePlaylist);
            } catch (...) {}
        });
    } else if (plan.start == upnext::ResumeStart::FromQueue) {
        addQueueOps(state, plan);
        if (plan.continuePlaylist != upnext::kNoIndex && plan.continuePlaylist < plCount)
            pm->set_playing_playlist(plan.continuePlaylist);
        pc->start(playback_control::track_command_play, true);
    } else {
        addQueueOps(state, plan);
    }
}

void restore() {
    try {
        auto state = loadState();
        if (state) {
            const upnext::ResumePlan plan = upnext::planResume(*state, takeSnapshot(*state));
            if (plan.start != upnext::ResumeStart::None || !plan.queue.empty()) {
                applyPlan(*state, plan);
                size_t queued = 0;
                for (const auto& op : plan.queue) if (op.entry != upnext::kNoIndex) ++queued;
                if (plan.start == upnext::ResumeStart::None) {
                    FB2K_console_formatter() << "[PlayVanced] Resumed: " << (unsigned)queued << " queued";
                } else {
                    const long secs = (long)plan.seekTo;
                    FB2K_console_formatter() << "[PlayVanced] Resumed: " << (unsigned)queued << " queued, at "
                                             << (unsigned)(secs / 60) << ":" << pfc::format_int(secs % 60, 2);
                }
            }
        }
    } catch (...) {
        console::error("[PlayVanced] Failed to restore playback state");
    }
    g_restored = true;
}

} // namespace

void PVResume_onInit() {
    if (!active()) {
        console::info("[PlayVanced] Queue Manager is installed; it handles resume after restart. "
                      "Remove it to let PlayVanced do it.");
        // Queue Manager owns the state while installed: drop ours so its keys are read once it is removed.
        try { fb2k::configStore::get()->setConfigString(kStateKey, ""); } catch (...) {}
        return;
    }
    // Deferred so it runs after on_init() completes and the audio system is ready.
    dispatch_async(dispatch_get_main_queue(), ^{ restore(); });
}

void PVResume_onQuit() {
    if (!active()) return;
    saveNow();
    g_quit = true;
}

void PVResume_onNewTrack(metadb_handle_ptr track) {
    if (!active()) return;
    g_shutdownStopped = false;
    const bool hadPendingSeek = g_pendingSeek;
    g_pendingSeek = false;
    try {
        // Cache it now: a shutdown stop before the next save must not keep the previous track.
        if (!captureLivePlaying() && track.is_valid()) {
            g_lastTrack = trackFromHandle(track);
            g_lastPosition = 0;
            g_haveLast = true;
        }
        if (hadPendingSeek && sameTrack(track, g_pendingTrack)) {
            const double resumeAt = g_pendingPosition;
            // Saved again if foobar2000 quits before the seek lands.
            g_lastPosition = resumeAt;
            dispatch_async(dispatch_get_main_queue(), ^{
                try {
                    auto pc = playback_control::get();
                    if (pc->is_playing() && pc->playback_can_seek()) pc->playback_seek(resumeAt);
                } catch (...) {}
            });
        }
    } catch (...) {}
    scheduleSave();
}

void PVResume_onStop(play_control::t_stop_reason reason) {
    if (!active()) return;
    if (reason == play_control::stop_reason_shutting_down) {
        // Keep the last playing track: the final save at on_quit needs it.
        g_shutdownStopped = true;
    } else {
        g_pendingSeek = false;
        g_haveLast = false;
        g_shutdownStopped = false;
    }
    scheduleSave();
}

void PVResume_onPause(bool) {
    if (!active()) return;
    try { g_lastPosition = playback_control::get()->playback_get_position(); } catch (...) {}
    scheduleSave();
}

void PVResume_onSeek(double time) {
    if (!active()) return;
    g_lastPosition = time;
    scheduleSave();
}

void PVResume_onTime(double time) {
    if (!active()) return;
    g_lastPosition = time;
    if (monotonicNow() - g_lastSave >= kPeriodicSaveSeconds) saveNow();
}

void PVResume_onQueueChanged() {
    if (!active()) return;
    scheduleSave();
}
