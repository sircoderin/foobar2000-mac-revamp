#pragma once

#include "../fb2k_sdk.h"

// Resume after restart: saves the playing track, position, continuation
// playlist and playback queue, and restores them (paused) at launch.
// All functions are called by foobar2000 on the main thread. They do nothing
// while Queue Manager is installed (it handles resume itself).

void PVResume_onInit();                                   // schedules the restore
void PVResume_onQuit();                                   // final synchronous save; no saves after this
void PVResume_onNewTrack(metadb_handle_ptr track);
void PVResume_onStop(play_control::t_stop_reason reason);
void PVResume_onPause(bool paused);
void PVResume_onSeek(double time);
void PVResume_onTime(double time);
void PVResume_onQueueChanged();
