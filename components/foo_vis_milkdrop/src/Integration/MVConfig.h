//
//  MVConfig.h
//  foo_vis_milkdrop
//
//  Persistent MilkDrop Visualizer settings (fb2k::configStore; cfg_var does not persist
//  on macOS v2). Main thread only.
//

#pragma once

#import <Foundation/Foundation.h>
#include <atomic>

NS_ASSUME_NONNULL_BEGIN

// Set by initquit::on_quit; nothing touches foobar2000 services afterwards.
extern std::atomic<bool> g_mvShutDown;

// Posted (main thread, no userInfo) when a user-facing setter changes a value
// (not for the last-preset bookkeeping).
extern NSString *const MVConfigDidChangeNotification;

// Default ~/Library/foobar2000-v2/milkdrop-presets/. Does not touch the filesystem.
NSString *MVPresetFolder(void);
// Same path; creates the folder first when it is the default one and missing (scan start).
NSString *MVEnsurePresetFolder(void);
void MVSetPresetFolder(NSString *path);

double MVAutoAdvanceSeconds(void);   // default 16 (MilkDrop 2)
void MVSetAutoAdvanceSeconds(double seconds);
double MVAutoAdvanceRandomSeconds(void);   // default 10: random 0..this extra per preset (clamped 0-30)
void MVSetAutoAdvanceRandomSeconds(double seconds);

BOOL MVShuffle(void);   // default YES
void MVSetShuffle(BOOL shuffle);

BOOL MVSimilarPresets(void);   // default YES: keep to the current style folder before moving on
void MVSetSimilarPresets(BOOL on);

// What "similar" means: 0 = style folder (default), 1 = preset settings (experimental).
typedef NS_ENUM(NSInteger, MVSimilarByMode) { MVSimilarByFolder = 0, MVSimilarBySettings = 1 };
MVSimilarByMode MVSimilarBy(void);
void MVSetSimilarBy(MVSimilarByMode mode);

// Change preset on beats (projectM hard-cut detection), blended. Default YES.
BOOL MVChangeOnBeat(void);
void MVSetChangeOnBeat(BOOL on);

// Preset blend (soft cut) length in seconds, clamped to 1-10. Default 5.
double MVBlendSeconds(void);
void MVSetBlendSeconds(double seconds);

// Follow the music's structure (track analysis drives preset changes). Default YES.
BOOL MVFollowStructure(void);
void MVSetFollowStructure(BOOL on);

// Structure-following pace: 0 calmer, 1 default, 2 busier (clamped). Default 1.
NSInteger MVPace(void);
void MVSetPace(NSInteger pace);

// Flash on the biggest drop of a track. Default YES.
BOOL MVFlashBiggestDrop(void);
void MVSetFlashBiggestDrop(BOOL on);

// Presets found too slow to draw, as paths relative to the preset folder (so a moved
// folder keeps the list). Stored as one newline-separated string.
NSArray<NSString *> *MVSlowPresets(void);
// Adds relPath and posts the change; NO when it was empty or already listed.
BOOL MVAddSlowPreset(NSString *relPath);
// Clears the list and posts the change (nothing when it is already empty).
void MVForgetSlowPresets(void);

// Input device to listen to while foobar2000 isn't playing: its Core Audio UID (@"" = Nothing,
// the default) and its last known name (shown when the device is unplugged).
NSString *MVIdleInputUID(void);
NSString *MVIdleInputName(void);
// Posts the change only when the uid changes. A non-empty uid with an empty name stores the uid as
// the name; an empty uid keeps the old name.
void MVSetIdleInput(NSString *uid, NSString *name);

// ~/Library/foobar2000-v2/milkdrop-shown.bin (presets already shown, kept across restarts). Pure path; any thread.
NSString *MVShownFilePath(void);

NS_ASSUME_NONNULL_END
