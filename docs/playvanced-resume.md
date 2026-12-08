# PlayVanced: resume after restart

Code: `extensions/foo_jl_playvanced_mac/src/Integration/PVResume.mm` (SDK glue). The planner and codec are pure C++ in `shared/UpNextCore.h` ("Resume after restart"), with tests in `shared/Tests/UpNextCoreTests.cpp`.

## Saved state
- Config key `foo_jl_playvanced.resume_state`: one string, written in one `fb2k::configStore` call.
- v1 record: newline-separated lines, tab-separated fields:
  - `resume v1` (header)
  - `playing<TAB>path<TAB>subsong<TAB>playlist<TAB>item` (only when a track was playing)
  - `pos<TAB>milliseconds`
  - `cont<TAB>continuation playlist name`
  - `queue<TAB>path<TAB>subsong<TAB>playlist<TAB>item` (one per queue entry, in order)
  - `end`
- Escapes in strings: `\\`, `\t`, `\n`. An index of `-` means none (no playlist location). Anything malformed decodes to nothing, so nothing is restored.

## Save timing
- New track, pause, seek, stop and queue change: save 2 s later. A newer event replaces a pending save (generation counter + `dispatch_after`).
- While playing: `on_playback_time` saves when 15 s (monotonic clock) have passed since the last save, so a crash loses at most about 15 s.
- `on_quit`: final synchronous save, then a quit flag stops all later saves.
- `g_restored`: no save runs before the restore at launch, so the saved state can't be overwritten before it is read.
- A shutdown stop (`stop_reason_shutting_down`) arrives before `on_quit`. The last playing track, location and position are cached so the final save still has them. A normal stop saves "nothing playing".

## Queue Manager gate and migration
- If a `ui_element_mac` with Queue Manager's GUID is registered, PVResume does nothing. At init it logs that, and it clears its own key: Queue Manager owns the state while installed, so a stale PlayVanced state must not win over Queue Manager's newer one after Queue Manager is removed.
- At launch, if the PlayVanced key is empty or invalid, the six `foo_jl_queue_manager.saved_*` keys are converted with `resumeStateFromQueueManager`. When that gives a state, the six keys are reset, so the migration runs once.

## Paused start at a playlist position
- The SDK has no call that starts a given playlist item paused without activating its playlist. `playback_control::start(cmd, paused)` acts on the focused item of the active playlist, and `playlist_execute_default_action` plays unpaused.
- So, as Queue Manager did: remember the active playlist, `set_playing_playlist`, activate the target, focus the item, `start(track_command_settrack, true)`, add the queue. 200 ms later, give back the previous active playlist and set the continuation playlist.
- `track_command_settrack` is marked "for internal use only" in `playback_control.h:27`. Queue Manager used it without problems.
- Starting at the location (not as a queue item) matters: foobar2000 only advances a playlist's position for normal plays, so a queued restore would continue from the playlist's first track.
- The seek to the saved position (only when it is > 0.5 s) is applied in `on_playback_new_track` once the restored track opens.
