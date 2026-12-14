//
//  MVInputDevices.h
//  foo_vis_milkdrop
//
//  Core Audio input devices (those with at least one input channel) and microphone
//  authorisation. Main thread only.
//

#pragma once

#import <Foundation/Foundation.h>
#include <vector>
#include "../Core/InputSourceCore.h"

NS_ASSUME_NONNULL_BEGIN

// Posted (main thread, no userInfo) when the device list or the microphone access state changes.
extern NSString *const MVInputDevicesDidChangeNotification;

@interface MVInputDevices : NSObject

+ (instancetype)shared;

// Cached, sorted by name (case-insensitive). Refreshed when Core Audio reports a device change.
- (std::vector<milk::InputDevice>)devices;
- (BOOL)isAvailable:(NSString *)uid;

// Microphone authorisation (read on every call).
- (milk::MicAccess)access;
// Asks macOS only while the state is Unknown; otherwise reports the current state without a prompt.
// `done` runs on the main thread.
- (void)requestAccess:(void (^)(milk::MicAccess))done;
- (void)openPrivacySettings;

// Removes the Core Audio listener (quit path). `shared` starts no listener afterwards.
- (void)shutdown;

@end

NS_ASSUME_NONNULL_END
