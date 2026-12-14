//
//  MVDropMarks.h
//  foo_vis_milkdrop
//
//  The M key: appends the playing track and position to
//  milkdrop-drop-marks.tsv in the foobar2000 profile folder, for tuning the
//  drop analysis against the user's ear (Tools/track_map.sh --marks).
//  Main thread; a one-line synchronous append.
//

#pragma once

#import <Foundation/Foundation.h>

NS_ASSUME_NONNULL_BEGIN

// Marks the drop at the playback position. Returns the text to show:
// "Drop marked at 6:24", "No track to mark" (nothing playing, a stream) or
// "Can't mark this track". Returns nil for a press within a second of the last.
NSString *_Nullable MVMarkDropNow(void);

NS_ASSUME_NONNULL_END
