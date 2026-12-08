# Resume after restart moves into PlayVanced: design

## Intent
foobar2000 picks up where it left off after a restart: the playing track, paused at the saved position,
with the queued songs and the playlist playback continues in. Today Queue Manager does this in the
background, although its panel is no longer in the layout. Moving the feature into PlayVanced lets
Queue Manager be uninstalled, so the ShellVanced setup is made only of the suite's own components
(ShellVanced, PlayVanced, AlbumViewVanced, optional MilkVanced and Bandcamp).

## Goals
- Same behaviour as today after a normal quit: the track starts paused at the saved position, playback
  continues in the same playlist (e.g. the rest of the album in Now Playing), and the queued songs come back.
- A crash or force-quit loses at most ~15 s of position, not the whole state (today: everything is lost).
- CUE / multi-track files resume on the right track (today: track 1 of the image).
- The visible playlist / ShellVanced page is the same after restore as before it.
- The restore decisions are pure and unit-tested (rule 4 of `docs/testable-core-pattern.md`).
- Switching over keeps the current spot: the first launch with the new PlayVanced restores what
  Queue Manager saved.

## Non-goals
- Replacing the Queue Manager panel (the Up Next popover already shows the list).
- Changing or deleting Queue Manager's code; it stays in the repo, the user uninstalls it.
- Remembering play/pause state: restore always starts paused, as today.

## Anti-goals
- Audible playback at launch.
- Two components restoring at once (doubled queue, two seeks).
- The visible page jumping at launch.

## Approaches
1. **PlayVanced (chosen, user's decision).** Always installed in the setup and already shows Up Next.
   Decisions go into `shared/UpNextCore.h` beside `planQueueRestore`; PlayVanced holds the SDK glue.
2. ShellVanced. Also always installed, but already the largest component (~18k lines) and this is
   playback, not navigation.
3. Fix it in place in Queue Manager. Least work, but the feature stays in an upstream component whose
   panel is unused, Queue Manager stays a required install, and every upstream merge collides.

## Design
- **Planner (pure, `shared/UpNextCore.h`)**: `planResume(saved, snapshot)`. Input: the saved state and a
  snapshot of what exists now (playlists by name with their items' path+subsong, live queue size, whether
  playback is already active). Output: start at (playlist, item) or by handle, or nothing; queue entries to
  re-add by location or by handle; continuation playlist; seek position (only above 0.5 s).
  Rules carried over from `QueueCallbackManager::restoreQueueState`
  (`extensions/foo_jl_queue_manager_mac/src/Integration/QueueCallbackManager.mm:329-498`):
  saved item index first, else the first item with the same path+subsong; continuation = playlist
  playing at save time, else the track's own; nothing is restored when the queue is non-empty or
  playback is already running.
- **What is saved**: playing track (path, subsong, playlist name, item index, position), continuation
  playlist name, and each playback-queue entry (playlist name + item index when it has a location, plus
  path+subsong always as the fallback). Subsong is saved everywhere (fixes the CUE bug).
- **When it is saved**: at quit, ~2 s after a new track / queue change / pause / seek, and every ~15 s
  while playing.
- **Glue (`extensions/foo_jl_playvanced_mac/src/Integration/PVResume.{h,mm}`)**: saves, takes the snapshot,
  applies the plan. Hooked into the existing `playvanced_init` (`Main.mm:65`) and the existing play and
  queue callbacks (`PlayVancedCallbacks.mm:168`, `:315`). Restore runs on the main queue after `on_init`.
  The seek after a slow-opening (streamed) track waits for that track's `on_playback_new_track`, as
  Queue Manager does today (`QueueCallbackManager.mm:122-137`, commit 55aae25).
- **Starting paused without changing the visible playlist**: prefer an SDK call that starts at
  (playlist, item) paused without activating that playlist. If none exists, keep today's sequence
  (activate, start paused, give the previous active playlist back) (`QueueCallbackManager.mm:446-482`).
- **Switchover**: on first launch, if PlayVanced has no saved state and Queue Manager's keys
  (`foo_jl_queue_manager.saved_*`) hold one, restore from those and clear them. If Queue Manager is still
  installed (its ui_element GUID is found), PlayVanced neither saves nor restores, and logs once to the
  console that Queue Manager should be removed.
- **Tests**: planner cases in `shared/Tests/UpNextCoreTests.cpp`. No build runs `shared/Tests` today, so
  PlayVanced's `Scripts/run_tests.sh` also runs `shared/scripts/run_tests.sh`, which gates the build.
- **Docs**: PlayVanced README (resume after restart), PlayVanced and global CHANGELOG, a line in
  `docs/shellvanced.md` that Queue Manager is no longer needed.

## Left to the builder
- Storage format (one versioned configStore string vs separate keys); one value written in one call is
  preferred, so a crash mid-save can't mix old and new fields.
- Exact debounce and periodic intervals within the goals above.
- Which SDK call achieves the paused start (see above).
