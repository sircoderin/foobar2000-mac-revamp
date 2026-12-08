//
//  PVSpectrumView.h
//  foo_player_bar
//
//  Background spectrum behind the Now Playing bar's controls (ported from
//  spotifast's player bar). Never takes mouse events.
//

#pragma once

#import <Cocoa/Cocoa.h>

NS_ASSUME_NONNULL_BEGIN

@interface PVSpectrumView : NSView

// Cover art the palette is taken from (nil = accent colour fallback).
@property (nonatomic, strong, nullable) NSImage *artworkImage;

@end

NS_ASSUME_NONNULL_END
