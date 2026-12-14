//
//  MVStructureFollower.h
//  foo_vis_milkdrop
//
//  Owns the map cache and the director for the playing track. Listens to
//  playback (new track, seek, stop) and the settings; looks the track's map
//  up or has MVTrackAnalyzer make it, then creates a vj::Director when the
//  track has a steady kick. The view asks it once per frame.
//
//  Main thread only. Tracks that are not followed (setting off, streams,
//  longer than 20 minutes, no steady kick, failed analysis) leave
//  `following` NO, so the view's timer runs.
//

#pragma once

#import <Foundation/Foundation.h>
#include "../Core/VJDirectorCore.h"

NS_ASSUME_NONNULL_BEGIN

@interface MVStructureFollower : NSObject

+ (instancetype)shared;

// A director is active for the playing track.
@property (readonly) BOOL following;
// Analysis pending, within kAnalysisHoldoffSeconds of the request and of the
// track start (playback position): the view holds its timer.
@property (readonly) BOOL holdingTimer;

// Once per frame: reads the playback position (plus kPositionOffsetSeconds,
// small backward jitter clamped) and asks the director. `lead`: seconds a
// drop's cut is issued ahead of the drop: the punch lead from
// vj::punchHardCutLead (load time, punch lead-in, one frame), or the plain
// load time when the punch shader is unavailable.
- (vj::Decision)updateWithHardCutLead:(double)lead;
// Seconds from the last update's position to the next drop; -1 when none or
// not following.
- (double)secondsToNextDrop;
// Dim and flash for the position of the last update; zero when not following.
- (vj::Visual)visual;
// The user changed the preset by hand: the director restarts its spacing.
- (void)noteManualChange;
// The view discarded the biggest-drop cut (lock): no flash for it.
- (void)cancelFlash;
// Multi-line overlay text (debug key).
- (NSString *)debugText;
// The view reports each preset load time.
- (void)noteLoadMilliseconds:(double)ms;
// Quit: stops callbacks, cancels analysis, drops the director. Idempotent.
- (void)shutdown;

@end

NS_ASSUME_NONNULL_END
