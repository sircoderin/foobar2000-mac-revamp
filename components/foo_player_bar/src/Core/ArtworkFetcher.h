#pragma once

#include "../fb2k_sdk.h"
#include <mutex>

#ifdef __OBJC__
@class PlayerBarController;
#endif

class PlayerBarCallbackManager {
public:
    static PlayerBarCallbackManager& instance();

#ifdef __OBJC__
    void registerController(PlayerBarController* controller);
    void unregisterController(PlayerBarController* controller);
#endif

    void onPlaybackNewTrack(metadb_handle_ptr track);
    void onPlaybackStarting(play_control::t_track_command command);
    void onPlaybackStop(play_control::t_stop_reason reason);
    void onPlaybackPause(bool paused);
    void onPlaybackTime(double time);
    void onPlaybackSeek(double time);
    void onVolumeChange(float newVolDb);
    void onPlaybackEdited(metadb_handle_ptr track);
    void onSelectionChanged();
    void onPlaybackOrderChanged(t_size order);
    void onUpNextChanged();
    void onUpNextItemsAdded(t_size count, bool playNext);

    metadb_handle_ptr getCurrentPlayingTrack() const;

private:
    PlayerBarCallbackManager() = default;
    metadb_handle_ptr m_playingTrack;
    mutable std::mutex m_trackMutex;
};

#ifdef __OBJC__
#import <Cocoa/Cocoa.h>

typedef void (^ArtworkCompletion)(NSImage * _Nullable image);

@interface ArtworkFetcher : NSObject

+ (instancetype)sharedFetcher;

- (nullable NSImage *)cachedImageForPath:(NSString *)path;
- (void)fetchArtworkForPath:(NSString *)path completion:(ArtworkCompletion)completion;
- (void)clearCache;

+ (NSImage *)placeholderImageOfSize:(CGFloat)size;

@end

#endif
