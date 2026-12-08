# Resume after restart in PlayVanced: Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** PlayVanced saves the playing track, position, queue and continuation playlist, and restores them paused at launch, so Queue Manager can be uninstalled.

**Architecture:** Pure, SDK-free types plus codec plus planner in `shared/UpNextCore.h`, tested by `shared/Tests/UpNextCoreTests.cpp`. A thin SDK glue file `PVResume.mm` in PlayVanced saves the state, takes a snapshot at launch, runs the planner and applies the plan. It is hooked into PlayVanced's existing init/quit and play/queue callbacks.

**Tech Stack:** C++17 (header-only core), Objective-C++ with the foobar2000 SDK (glue), fb2k::configStore.

**Spec:** `docs/superpowers/specs/2026-12-08-playvanced-resume-design.md`

## Global Constraints
- Build only with `extensions/foo_jl_playvanced_mac/Scripts/build.sh`. Never call xcodebuild directly. A build counts only if the output shows `BUILD SUCCEEDED`.
- `shared/UpNextCore.h` stays SDK-free and AppKit-free, C++17, header-only, `namespace upnext`.
- Do not modify anything under `extensions/foo_jl_queue_manager_mac/`.
- Branch `development`. Commit with `timeout 10 git commit ...`. If that fails or times out, retry with `--no-gpg-sign` and report the SHA as unsigned. Never push.
- Config key (new): `foo_jl_playvanced.resume_state` (one string, written in one call).
- Legacy keys (read once, then cleared): `foo_jl_queue_manager.saved_queue_paths`, `.saved_playing_index`, `.saved_playback_position` (centiseconds), `.saved_playing_playlist`, `.saved_playing_playlist_item`, `.saved_continuation_playlist`.
- Queue Manager ui_element GUID: `{0x0d93e6fe, 0x9dc3, 0x4339, {0x9b, 0xbf, 0x53, 0x2d, 0xa3, 0x5d, 0x4e, 0xc5}}`.
- Timings: save ~2 s after a new track, queue change, pause or seek; every 15 s while playing; seek on restore only when position > 0.5 s; restore always starts paused.
- CHANGELOG style: one line per item, bold area name, short description (see repo `CLAUDE.md`).

## Review Focus
1. **Corrupt or truncated saved state.** Restore nothing and don't crash. Pinned by the codec tests in Task 1.
2. **CUE / multi-track images.** Same path with a different subsong must not match. Pinned by the "cue subsong" planner test in Task 1.
3. **The same track twice in a playlist.** The saved index wins over the first match. Pinned by the "duplicate" planner test in Task 1.
4. **A playlist renamed or deleted between quit and launch.** Fall back to the queue by handle. Pinned by the "playlist gone" planner test in Task 1.
5. **Something already restored or playing at launch** (foobar itself, or another component). PlayVanced restores nothing. Pinned by the "already active" and "live queue" planner tests in Task 1. The Queue Manager guard is checked by hand in Task 2.

---

### Task 1: Pure resume core, codec, legacy conversion, and shared tests gating PlayVanced's build

**Files:**
- Modify: `shared/UpNextCore.h`: add a `// ---- Resume after restart ----` section after `planQueueRestore` (ends near line 193). Reuse `kNoIndex`.
- Modify: `shared/Tests/UpNextCoreTests.cpp`: add sections before `TEST_MAIN_END()`.
- Modify: `extensions/foo_jl_playvanced_mac/Scripts/build.sh:39-45`: also run `shared/scripts/run_tests.sh` in the test gate.
- Add to the commit: the spec and this plan (`docs/superpowers/specs/2026-12-08-playvanced-resume-design.md`, `docs/superpowers/plans/2026-12-08-playvanced-resume.md`).

**Interfaces:**
- Produces (all `inline`, in `namespace upnext`):
```cpp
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
std::vector<std::string> referencedPlaylistNames(const ResumeState& s);
ResumePlan planResume(const ResumeState& s, const ResumeSnapshot& snap);
std::string encodeResumeState(const ResumeState& s);
std::optional<ResumeState> decodeResumeState(std::string_view text);
std::optional<ResumeState> resumeStateFromQueueManager(std::string_view paths, int64_t playingIndex,
    int64_t positionCentis, std::string_view playingPlaylist, int64_t playingPlaylistItem,
    std::string_view continuation);
```

- [ ] **Step 1: Confirm the baseline.** Run `shared/scripts/run_tests.sh`. Expected: both binaries print `TESTS PASSED`.

- [ ] **Step 2: Write the failing tests** in `shared/Tests/UpNextCoreTests.cpp`. Add these file-scope helpers:
```cpp
static ResumeTrack T(std::string path, uint32_t sub = 0, std::string pl = "", size_t item = kNoIndex) {
    ResumeTrack t; t.path = std::move(path); t.subsong = sub; t.playlist = std::move(pl); t.item = item; return t;
}
static ResumePlaylist P(std::string name, size_t index, std::vector<std::pair<std::string, uint32_t>> items) {
    ResumePlaylist p; p.name = std::move(name); p.index = index; p.items = std::move(items); return p;
}
static ResumeState playingAt(size_t item) {  // "/a.flac" in "Now Playing" at item, 61.25 s, one orphan queued
    ResumeState s; s.hasPlaying = true; s.playing = T("/a.flac", 0, "Now Playing", item);
    s.position = 61.25; s.continuation = "Now Playing"; s.queue = {T("/q.flac")}; return s;
}
```
Then add these sections:
```cpp
g_context = "resume codec";
{ ResumeState s; s.hasPlaying = true; s.playing = T("/m/a\tb.flac", 2, "Now\nPlaying", 7); s.position = 61.25;
  s.continuation = "Albums"; s.queue = {T("/m/q.mp3"), T("/m/c.flac", 3, "Now Playing", 9)};
  auto d = decodeResumeState(encodeResumeState(s));
  CHECK(d.has_value(), "round trip decodes");
  CHECK(d->hasPlaying && d->playing.path == "/m/a\tb.flac" && d->playing.subsong == 2, "playing path+subsong");
  CHECK(d->playing.playlist == "Now\nPlaying" && d->playing.item == 7, "playing location");
  CHECK_FLOAT_EQ(d->position, 61.25, "position");
  CHECK(d->continuation == "Albums", "continuation");
  CHECK_EQ(d->queue.size(), 2, "queue size");
  CHECK(d->queue[0].playlist.empty() && d->queue[0].item == kNoIndex, "orphan entry");
  CHECK(d->queue[1].subsong == 3 && d->queue[1].playlist == "Now Playing" && d->queue[1].item == 9, "located entry");
  std::string enc = encodeResumeState(s);
  CHECK(!decodeResumeState(enc.substr(0, enc.size() - 4)), "truncated rejected"); }
{ auto d = decodeResumeState(encodeResumeState(ResumeState{}));
  CHECK(d && !d->hasPlaying && d->queue.empty(), "empty state round trips"); }
CHECK(!decodeResumeState(""), "empty string");
CHECK(!decodeResumeState("garbage"), "garbage");
CHECK(!decodeResumeState("resume v2\nend\n"), "unknown version");

g_context = "planResume";
{ ResumeSnapshot snap; snap.playlists = {P("Now Playing", 4, {{"/x",0},{"/y",0},{"/a.flac",0},{"/z",0}})};
  auto p = planResume(playingAt(2), snap);
  CHECK(p.start == ResumeStart::AtLocation, "at location");
  CHECK_EQ(p.startPlaylist, 4, "start playlist"); CHECK_EQ(p.startItem, 2, "start item");
  CHECK_EQ(p.continuePlaylist, 4, "continue in own playlist");
  CHECK_FLOAT_EQ(p.seekTo, 61.25, "seek");
  CHECK_EQ(p.queue.size(), 1, "one queued"); CHECK(p.queue[0].entry == 0 && !p.queue[0].byLocation, "orphan by handle"); }
{ ResumeSnapshot snap; snap.playlists = {P("Now Playing", 4, {{"/a.flac",0},{"/x",0},{"/y",0}})};
  CHECK_EQ(planResume(playingAt(2), snap).startItem, 0, "moved: found by scan"); }
{ ResumeSnapshot snap; snap.playlists = {P("Now Playing", 4, {{"/a.flac",0},{"/x",0},{"/a.flac",0}})};
  CHECK_EQ(planResume(playingAt(2), snap).startItem, 2, "duplicate: saved index wins"); }
{ ResumeState s = playingAt(0); s.playing = T("/img.flac", 3, "Now Playing", 0);
  ResumeSnapshot snap; snap.playlists = {P("Now Playing", 4, {{"/img.flac",1},{"/img.flac",2},{"/img.flac",3}})};
  CHECK_EQ(planResume(s, snap).startItem, 2, "cue subsong"); }
{ auto p = planResume(playingAt(2), ResumeSnapshot{});
  CHECK(p.start == ResumeStart::FromQueue, "playlist gone: from queue");
  CHECK_EQ(p.queue.size(), 2, "playing + queued");
  CHECK(p.queue[0].entry == kNoIndex && !p.queue[0].byLocation, "playing first, by handle");
  CHECK_EQ(p.queue[1].entry, 0, "then the queue");
  CHECK_EQ(p.continuePlaylist, kNoIndex, "no continuation"); }
{ ResumeState s = playingAt(2); s.continuation = "Albums";
  ResumeSnapshot snap; snap.playlists = {P("Now Playing", 4, {{"/x",0},{"/y",0},{"/a.flac",0}}), P("Albums", 1, {})};
  CHECK_EQ(planResume(s, snap).continuePlaylist, 1, "continuation elsewhere"); }
{ ResumeState s = playingAt(2); s.continuation = "Gone";
  ResumeSnapshot snap; snap.playlists = {P("Now Playing", 4, {{"/x",0},{"/y",0},{"/a.flac",0}})};
  CHECK_EQ(planResume(s, snap).continuePlaylist, 4, "continuation missing: own playlist"); }
{ ResumeState s = playingAt(2); s.queue = {T("/b.flac", 0, "Now Playing", 3), T("/c.flac", 0, "Now Playing", 1)};
  ResumeSnapshot snap; snap.playlists = {P("Now Playing", 4, {{"/x",0},{"/y",0},{"/a.flac",0},{"/b.flac",0}})};
  auto p = planResume(s, snap);
  CHECK(p.queue[0].byLocation && p.queue[0].playlist == 4 && p.queue[0].item == 3, "queued by location");
  CHECK(!p.queue[1].byLocation, "queued entry gone from playlist: by handle"); }
{ ResumeState s = playingAt(2); s.position = 0.4;
  ResumeSnapshot snap; snap.playlists = {P("Now Playing", 4, {{"/x",0},{"/y",0},{"/a.flac",0}})};
  CHECK_FLOAT_EQ(planResume(s, snap).seekTo, 0, "short position: no seek"); }
{ ResumeSnapshot snap; snap.playbackActive = true;
  auto p = planResume(playingAt(2), snap); CHECK(p.start == ResumeStart::None && p.queue.empty(), "already active"); }
{ ResumeSnapshot snap; snap.liveQueueCount = 1;
  auto p = planResume(playingAt(2), snap); CHECK(p.start == ResumeStart::None && p.queue.empty(), "live queue"); }
{ ResumeState s; s.queue = {T("/q1.flac"), T("/q2.flac")};
  auto p = planResume(s, ResumeSnapshot{});
  CHECK(p.start == ResumeStart::None && p.queue.size() == 2, "queue only: re-added, no start");
  CHECK_FLOAT_EQ(p.seekTo, 0, "queue only: no seek"); CHECK_EQ(p.continuePlaylist, kNoIndex, "queue only: no continuation"); }
{ auto p = planResume(ResumeState{}, ResumeSnapshot{}); CHECK(p.start == ResumeStart::None && p.queue.empty(), "empty"); }

g_context = "referencedPlaylistNames";
{ ResumeState s = playingAt(2); s.continuation = "Albums"; s.queue = {T("/q", 0, "Now Playing", 1), T("/r"), T("/s", 0, "Mix", 0)};
  auto n = referencedPlaylistNames(s);
  CHECK(n == std::vector<std::string>({"Now Playing", "Albums", "Mix"}), "unique, first-seen order, no blanks"); }

g_context = "resumeStateFromQueueManager";
{ auto s = resumeStateFromQueueManager("/a\n/b\n/c", 1, 6125, "Now Playing", 5, "Albums");
  CHECK(s && s->hasPlaying && s->playing.path == "/b" && s->playing.subsong == 0, "playing from index");
  CHECK(s->playing.playlist == "Now Playing" && s->playing.item == 5, "playing location");
  CHECK_FLOAT_EQ(s->position, 61.25, "centiseconds");
  CHECK(s->continuation == "Albums", "continuation");
  CHECK(s->queue.size() == 2 && s->queue[0].path == "/a" && s->queue[1].path == "/c", "rest is the queue, in order"); }
{ auto s = resumeStateFromQueueManager("/a\n\n/b", -1, 0, "", -1, "Albums");
  CHECK(s && !s->hasPlaying && s->queue.size() == 2 && s->continuation.empty(), "no playing; blank lines skipped"); }
{ auto s = resumeStateFromQueueManager("/a\n/b", 7, 100, "", -1, "");
  CHECK(s && !s->hasPlaying && s->queue.size() == 2, "index out of range: all queued"); }
{ auto s = resumeStateFromQueueManager("/a", 0, 100, "Now Playing", -1, "");
  CHECK(s && s->playing.item == kNoIndex, "item -1: no index"); }
CHECK(!resumeStateFromQueueManager("", 0, 0, "", -1, ""), "empty paths: nothing");
```

- [ ] **Step 3: Run the tests to see them fail.** Run `shared/scripts/run_tests.sh`. Expected: compile errors naming `ResumeTrack` / `planResume` (not defined).

- [ ] **Step 4: Implement the Interfaces block in `shared/UpNextCore.h`.** Rules:
  - **Codec.** The first line is `resume v1` and the last line is `end`. A missing `end` or any other version decodes to `nullopt`. Fields are line-based. Escape `\\`, `\t` and `\n` inside strings, so paths and playlist names with tabs or newlines round-trip. Store `kNoIndex` as `-`. Store position with millisecond precision.
  - **Locating a track** (playing and queue entries). Find the snapshot playlist with the same name. Use the saved `item` when that index holds the same path and subsong. Otherwise use the first item with the same path and subsong. Otherwise the track has no location.
  - **Planning, in this order:**
    - `playbackActive` or `liveQueueCount > 0` gives an empty plan.
    - A playing track that can be located gives `AtLocation`. Its queue ops are the saved queue only.
    - A playing track that can't be located gives `FromQueue`. The first op is `{kNoIndex, false}`, followed by the saved queue.
    - With no playing track the start is `None`, and the saved queue is still re-added.
    - Each queue entry is added `byLocation` when it can be located, otherwise by handle.
    - `continuePlaylist` is set only when there is a playing track: the snapshot index of `continuation` if it exists, else `startPlaylist`. With `FromQueue` and no continuation it stays `kNoIndex`.
    - `seekTo` is `position` when there is a playing track and `position > 0.5`, else 0.
  - **Legacy conversion.** Mirrors `QueueCallbackManager::restoreQueueState` parsing (`extensions/foo_jl_queue_manager_mac/src/Integration/QueueCallbackManager.mm:331-350`): newline-separated, blank lines skipped, subsong 0. Continuation is kept only when there is a playing track.

- [ ] **Step 5: Run the tests to see them pass.** Run `shared/scripts/run_tests.sh`. Expected: `TESTS PASSED` for both binaries.

- [ ] **Step 6: Gate PlayVanced's build on the shared tests.** In `extensions/foo_jl_playvanced_mac/Scripts/build.sh`, change the test gate (`:39`) to `if ! "$SCRIPT_DIR/run_tests.sh" || ! "$SCRIPT_DIR/../../../shared/scripts/run_tests.sh"; then`. Leave the `TESTS FAILED` banner as it is.

- [ ] **Step 7: Verify the gate.** From `extensions/foo_jl_playvanced_mac/`, run `./Scripts/build.sh`. Expected: every PlayVanced test binary and both shared test binaries (`ArtistNamesTests`, `UpNextCoreTests`) print `TESTS PASSED`, then `BUILD SUCCEEDED`. `git status` shows no files under `shared/build/` (ignored by `build/`).

- [ ] **Step 8: Commit.**
```bash
git add shared/UpNextCore.h shared/Tests/UpNextCoreTests.cpp extensions/foo_jl_playvanced_mac/Scripts/build.sh \
  docs/superpowers/specs/2026-12-08-playvanced-resume-design.md docs/superpowers/plans/2026-12-08-playvanced-resume.md
timeout 10 git commit -m "feat(shared): resume-after-restart planner and codec; PlayVanced build runs shared tests"
```

---

### Task 2: PlayVanced glue: save, restore, switchover, docs

**Files:**
- Create: `extensions/foo_jl_playvanced_mac/src/Integration/PVResume.h`, `PVResume.mm`
- Modify: `extensions/foo_jl_playvanced_mac/src/Integration/Main.mm:65-76` (`playvanced_init`)
- Modify: `extensions/foo_jl_playvanced_mac/src/Integration/PlayVancedCallbacks.mm:168-212` (play callback), `:310-313` (queue callback)
- Modify: `extensions/foo_jl_playvanced_mac/README.md`, `extensions/foo_jl_playvanced_mac/CHANGELOG.md` (`[Unreleased]`), root `CHANGELOG.md` (PlayVanced section, `:698`), `docs/shellvanced.md:66`

**Interfaces:**
- Consumes: everything Task 1 produces. Include `shared/UpNextCore.h` the way PlayVanced already includes `shared/UpNext.h`.
- Produces (`PVResume.h`, plain C++ linkage, all called on the main thread by foobar2000):
```cpp
void PVResume_onInit();                                   // schedules the restore
void PVResume_onQuit();                                   // final synchronous save; no saves after this
void PVResume_onNewTrack(metadb_handle_ptr track);
void PVResume_onStop(play_control::t_stop_reason reason);
void PVResume_onPause(bool paused);
void PVResume_onSeek(double time);
void PVResume_onTime(double time);
void PVResume_onQueueChanged();
```

- [ ] **Step 1: Implement `PVResume.mm`.**
  - **Gate.** If a `ui_element_mac` with the Queue Manager GUID (Global Constraints) is registered, every function is a no-op. `PVResume_onInit` logs once: `[PlayVanced] Queue Manager is installed; it handles resume after restart. Remove it to let PlayVanced do it.` Use the enumerate pattern of `SVElementAvailable` (`extensions/foo_jl_shellvanced_mac/src/Integration/ElementHost.mm:26-35`).
  - **Save** (`saveNow()`). Build a `ResumeState`:
    - **Playing track:** the current playing handle's `get_location()` path and subsong. Location comes from `get_playing_item_location` (playlist name plus index) when available.
    - **Position:** `playback_control::get()->playback_get_position()`.
    - **Continuation:** the name of `get_playing_playlist()`.
    - **Queue:** `queue_get_contents`. Each entry gets its path and subsong, plus playlist name and item when `m_playlist` is valid.
    - **After a stop with reason ≠ `stop_reason_shutting_down`:** save with `hasPlaying = false`.
    - **After a shutdown stop:** keep the last playing track, location and position, as `QueueCallbackManager.mm:157-169` does.
    - **Restored track not opened yet:** if a pending seek is set and nothing is playing (a slow stream at quit), save the pending track and position (`QueueCallbackManager.mm:249-255`).
    - **Write** `encodeResumeState(...)` to `foo_jl_playvanced.resume_state` with `fb2k::configStore::get()->setConfigString`.
  - **Scheduling.**
    - New track, pause, seek, stop and queue change each schedule `saveNow()` 2 s later. A newer event replaces a pending one (use a generation counter with `dispatch_after`).
    - `PVResume_onTime` calls `saveNow()` when 15 s have passed since the last save.
    - `PVResume_onQuit` calls `saveNow()`, then sets a quit flag. After that, pending and new saves do nothing.
  - **Restore** (`PVResume_onInit` → `dispatch_async(main)`):
    1. Read and decode `foo_jl_playvanced.resume_state`. If that is empty or invalid, build the state from the six legacy keys with `resumeStateFromQueueManager`. If the legacy keys gave a state, set all six back to their empty values: `""` for strings, `-1` for `saved_playing_index` and `saved_playing_playlist_item`, `0` for `saved_playback_position`.
    2. Build a `ResumeSnapshot`. For each name in `referencedPlaylistNames(state)`, `find_playlist`, then read its items' path and subsong. Set `liveQueueCount = queue_get_count()` and `playbackActive = is_playing()`.
    3. Apply `planResume`:
       - **`AtLocation`:** follow `QueueCallbackManager.mm:446-457` and `:467-484`: remember the active playlist, `set_playing_playlist`, activate if different, focus the item, `start(track_command_settrack, true)`, then add the queue ops. 200 ms later, give back the previous active playlist and `set_playing_playlist(continuePlaylist)` if it differs. First check the SDK headers (`SDK-2025-03-07/foobar2000/SDK/playlist.h`, `play_control.h`) for a call that starts a playlist item paused without activating its playlist. If one exists, use it instead of the activate-and-restore sequence and note it in the commit message.
       - **`FromQueue`:** add the queue ops (the playing track first). Then `set_playing_playlist(continuePlaylist)` if set, then `start(track_command_play, true)`.
       - **`None`:** add the queue ops only.
       - **Queue ops:** by location with `queue_add_item_playlist`, by handle with `metadb::get()->handle_create(path, subsong)` and `queue_add_item`.
       - **Seek:** if `seekTo > 0`, store a pending seek (path, subsong, position). `PVResume_onNewTrack` seeks when the new track has that path and subsong and `is_playing() && playback_can_seek()`, then clears it. A non-matching new track also clears it (`QueueCallbackManager.mm:122-137`).
    4. Log `[PlayVanced] Resumed: <n> queued, at <m:ss>` when something was restored.
  - **Errors.** Wrap every SDK block in `try { } catch (...) {}`, as the surrounding PlayVanced code does.

- [ ] **Step 2: Hook it in.**
  - **`playvanced_init`** (`Main.mm`): `on_init` calls `PVResume_onInit()`. `on_quit` calls `PVResume_onQuit()` before the existing teardown.
  - **`playvanced_play_callback`:** add `PVResume_onNewTrack/onStop/onPause/onSeek/onTime` next to the existing forwards. The flags already include all of them.
  - **`playvanced_queue_callback::on_changed`:** add `PVResume_onQueueChanged()`.

- [ ] **Step 3: Docs.**
  - **PlayVanced README:** a "Resume after restart" bullet. The track comes back paused at its position, with the queue and the playlist playback continues in. Queue Manager is no longer needed and should be removed.
  - **CHANGELOGs:** under `[Unreleased] ### Added` in the PlayVanced CHANGELOG, add `- **Resume after restart**: The playing track comes back paused at its position with the queue and continuation playlist; saved every 15 s and after changes, so a crash loses little; replaces Queue Manager's restore.` Add the same line to the root `CHANGELOG.md` PlayVanced section.
  - **`docs/shellvanced.md:66`:** add that PlayVanced now restores playback after a restart, so Queue Manager can be uninstalled.

- [ ] **Step 4: Build.** From `extensions/foo_jl_playvanced_mac/`, run `./Scripts/build.sh --regenerate` (a new source file was added). Expected: `TESTS PASSED` lines, then `BUILD SUCCEEDED`. Do not pass `--install`; installing is done after review.

- [ ] **Step 5: Commit.**
```bash
git add extensions/foo_jl_playvanced_mac docs/shellvanced.md CHANGELOG.md
timeout 10 git commit -m "feat(playvanced): resume after restart (playing track, position, queue); replaces Queue Manager's restore"
```

- [ ] **Step 6: Manual check after install** (done by the orchestrator with the user's go-ahead, once Queue Manager is uninstalled):
  1. Play an album from ShellVanced, seek to about 1:00, queue one song, quit.
  2. Relaunch: the song is paused at about 1:00, Up Next shows the queued song, and the visible page is unchanged. Press play: it continues and moves on to the next album track.
  3. Force-quit (`kill -9`) during playback 20 s after a seek. Relaunch: the position is within about 15 s.
  4. With Queue Manager reinstalled, PlayVanced logs the "Queue Manager is installed" line and restores nothing itself.
