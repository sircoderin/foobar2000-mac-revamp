//
//  MVInputCapture.h
//  foo_vis_milkdrop
//
//  Captures one Core Audio input device (a HAL input unit) into a stereo buffer and
//  tracks whether it is sounding. Public methods run on the main thread unless noted.
//

#pragma once

#import <Foundation/Foundation.h>
#include <vector>

NS_ASSUME_NONNULL_BEGIN

@interface MVInputCapture : NSObject

+ (instancetype)shared;

// nil or empty closes. A different uid closes the old device and opens the new one. Opens only while the
// microphone access is granted (asks once while it is unknown) and the device is available; otherwise it
// logs once and stays closed, and retries when MVInputDevicesDidChangeNotification arrives.
- (void)setWantedUID:(nullable NSString *)uid name:(nullable NSString *)name;

@property (nonatomic, readonly) BOOL open;

// Same contract as MVAudioFeed: any thread; interleaved stereo, at most 8192 frames kept (oldest dropped);
// NO and 0 frames when empty.
- (BOOL)copyLatestStereoFrames:(std::vector<float> &)out frames:(size_t *)frames;

// Any thread. Sound within the last second (above -60 dBFS); and seconds since that ended (1e9 when never).
- (BOOL)sounding;
- (double)secondsSinceStopped;

// Main thread; called when `open` changes and when `sounding` changes.
@property (nonatomic, copy, nullable) void (^onStateChange)(void);

// Closes and stops listening (quit path). Idempotent.
- (void)shutdown;

@end

NS_ASSUME_NONNULL_END
