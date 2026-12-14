//
//  MVListenMenu.h
//  foo_vis_milkdrop
//
//  The "listen to" choices shared by the hover menu and the Preferences popup.
//

#pragma once

#import <AppKit/AppKit.h>

NS_ASSUME_NONNULL_BEGIN

// Items for the current setting, device list and microphone access (main thread). The heading is included
// only when asked (disabled). A separator comes before the access item. Checked items have state On.
// Enabled choosable items get `target`/`action`; each item's representedObject describes its choice.
NSArray<NSMenuItem *> *MVListenMenuItems(BOOL includeHeading, id _Nullable target, SEL _Nullable action);

// Applies a choice made on one of those items: sets the idle input (and asks for microphone access while it
// is unknown), or opens Privacy Settings. Anything else does nothing.
void MVApplyListenChoice(NSMenuItem *item);

NS_ASSUME_NONNULL_END
