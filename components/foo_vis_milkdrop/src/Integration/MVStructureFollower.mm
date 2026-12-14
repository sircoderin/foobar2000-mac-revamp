//
//  MVStructureFollower.mm
//  foo_vis_milkdrop
//

#import "MVStructureFollower.h"
#import "MVConfig.h"
#import "MVTrackAnalyzer.h"
#import <QuartzCore/QuartzCore.h>
#include "../fb2k_sdk.h"
#include "../Core/MapCacheCore.h"
#include "../Core/StructureFollowerCore.h"

#include <dlfcn.h>
#include <memory>
#include <string>

#if DEBUG
#define MV_ASSERT_MAIN_THREAD() NSAssert(NSThread.isMainThread, @"MVStructureFollower is main-thread only")
#else
#define MV_ASSERT_MAIN_THREAD() ((void)0)
#endif

@interface MVStructureFollower ()
- (void)mv_newTrack:(metadb_handle_ptr)track;
- (void)mv_seek:(double)seconds;
- (void)mv_stop;
@end

namespace {

// MediaAccessibility is resolved at run time (no link-time dependency):
// "Dim flashing lights" turns the biggest-drop flash off.
void *mediaAccessibility() {
    static void *handle;
    static dispatch_once_t once;
    dispatch_once(&once, ^{
        handle = dlopen("/System/Library/Frameworks/MediaAccessibility.framework/MediaAccessibility",
                        RTLD_LAZY | RTLD_LOCAL);
    });
    return handle;
}

BOOL dimFlashingLights() {
    typedef bool (*DimFn)(void);
    static DimFn fn;
    static dispatch_once_t once;
    dispatch_once(&once, ^{
        if (void *h = mediaAccessibility()) fn = (DimFn)dlsym(h, "MADimFlashingLightsEnabled");
    });
    return fn ? (BOOL)fn() : NO;
}

NSString *dimFlashingLightsNotificationName() {
    void *h = mediaAccessibility();
    if (!h) return nil;
    CFStringRef *name = (CFStringRef *)dlsym(h, "kMADimFlashingLightsChangedNotification");
    return (name && *name) ? (__bridge NSString *)*name : nil;
}

class MVFollowerPlayObserver : public play_callback_impl_base {
public:
    explicit MVFollowerPlayObserver(MVStructureFollower *owner)
        : play_callback_impl_base(flag_on_playback_new_track | flag_on_playback_seek | flag_on_playback_stop),
          m_owner(owner) {}
    void on_playback_new_track(metadb_handle_ptr track) override { [m_owner mv_newTrack:track]; }
    void on_playback_seek(double seconds) override { [m_owner mv_seek:seconds]; }
    void on_playback_stop(play_control::t_stop_reason) override { [m_owner mv_stop]; }
private:
    __weak MVStructureFollower *m_owner;
};

} // namespace

@implementation MVStructureFollower {
    MVFollowerPlayObserver *_observer;
    id _dimObserver;
    vj::MapCache _cache;
    std::unique_ptr<vj::Director> _director;
    vj::DirectorSettings _settings;
    BOOL _followOn;
    std::string _key;               // the playing track's key, "" when nothing plays
    vj::TimerReason _reason;
    double _requestTime;            // CACurrentMediaTime when the pending analysis was requested
    vj::PositionClamp _clamp;
    double _lastPosition;           // what the director last saw
    double _loadMs;                 // last preset load time, -1 before the first
    BOOL _shutDown;
}

+ (instancetype)shared {
    static MVStructureFollower *shared;
    static dispatch_once_t once;
    dispatch_once(&once, ^{ shared = [[MVStructureFollower alloc] init]; });
    return shared;
}

- (instancetype)init {
    if ((self = [super init])) {
        _reason = vj::TimerReason::NoTrack;
        _loadMs = -1;
        _followOn = MVFollowStructure();
        [self mv_readSettings];
        if (g_mvShutDown.load()) {
            _shutDown = YES;
            return self;
        }
        NSNotificationCenter *nc = [NSNotificationCenter defaultCenter];
        [nc addObserver:self selector:@selector(mv_configChanged:) name:MVConfigDidChangeNotification object:nil];
        if (NSString *name = dimFlashingLightsNotificationName()) {
            __weak MVStructureFollower *weakSelf = self;
            _dimObserver = [nc addObserverForName:name object:nil queue:[NSOperationQueue mainQueue]
                                       usingBlock:^(NSNotification *note) { [weakSelf mv_configChanged:nil]; }];
        }
        try {
            _observer = new MVFollowerPlayObserver(self);
        } catch (...) {
            _observer = nullptr;
        }
        [self mv_startNowPlaying];
    }
    return self;
}

- (void)dealloc {
    [[NSNotificationCenter defaultCenter] removeObserver:self];
    if (_dimObserver) [[NSNotificationCenter defaultCenter] removeObserver:_dimObserver];
    if (_observer && !g_mvShutDown.load()) delete _observer;
    _observer = nullptr;
}

#pragma mark - Public

- (BOOL)following {
    MV_ASSERT_MAIN_THREAD();
    return _director != nullptr;
}

- (BOOL)holdingTimer {
    MV_ASSERT_MAIN_THREAD();
    // Counted from the track start: a mid-track open or switch-on never holds the timer.
    return vj::holdingTimer(_reason, CACurrentMediaTime() - _requestTime) &&
           [self mv_position] < vj::kAnalysisHoldoffSeconds;
}

- (vj::Decision)updateWithHardCutLead:(double)lead {
    MV_ASSERT_MAIN_THREAD();
    if (_shutDown || !_director || g_mvShutDown.load()) return {};
    _lastPosition = _clamp.apply([self mv_position]);
    return _director->update(_lastPosition, lead);
}

- (double)secondsToNextDrop {
    MV_ASSERT_MAIN_THREAD();
    if (_shutDown || !_director) return -1;
    return _director->status(_lastPosition).nextDropSeconds;
}

- (vj::Visual)visual {
    MV_ASSERT_MAIN_THREAD();
    if (_shutDown || !_director) return {};
    return _director->visualAt(_lastPosition);
}

- (void)noteManualChange {
    MV_ASSERT_MAIN_THREAD();
    if (_director) _director->noteManualChange(_lastPosition);
}

- (void)cancelFlash {
    MV_ASSERT_MAIN_THREAD();
    if (_director) _director->cancelFlash();
}

- (NSString *)debugText {
    MV_ASSERT_MAIN_THREAD();
    const std::string text = _director ? vj::statusText(_director->status(_lastPosition), _loadMs)
                                       : vj::timerStatusText(_reason, _loadMs);
    return [NSString stringWithUTF8String:text.c_str()] ?: @"";
}

- (void)noteLoadMilliseconds:(double)ms {
    MV_ASSERT_MAIN_THREAD();
    _loadMs = ms;
}

- (void)shutdown {
    MV_ASSERT_MAIN_THREAD();
    if (_shutDown) return;
    _shutDown = YES;
    [[NSNotificationCenter defaultCenter] removeObserver:self];
    if (_dimObserver) [[NSNotificationCenter defaultCenter] removeObserver:_dimObserver];
    _dimObserver = nil;
    delete _observer;   // services are still alive during initquit::on_quit
    _observer = nullptr;
    [[MVTrackAnalyzer shared] cancel];
    [self mv_clearTrack];
}

#pragma mark - Playback

// Playback position plus the offset; 0 when it cannot be read.
- (double)mv_position {
    if (g_mvShutDown.load()) return _lastPosition;
    try {
        return playback_control::get()->playback_get_position() + vj::kPositionOffsetSeconds;
    } catch (...) {
        return _lastPosition;
    }
}

- (BOOL)mv_paused {
    if (g_mvShutDown.load()) return NO;
    try {
        return playback_control::get()->is_paused() ? YES : NO;
    } catch (...) {
        return NO;
    }
}

- (void)mv_startNowPlaying {
    if (_shutDown || g_mvShutDown.load()) return;
    metadb_handle_ptr track;
    try {
        if (!playback_control::get()->get_now_playing(track)) track.release();
    } catch (...) {
        track.release();
    }
    [self mv_newTrack:track];
}

- (void)mv_clearTrack {
    _director.reset();
    _clamp.clear();
    _key.clear();
    _reason = vj::TimerReason::NoTrack;
}

- (void)mv_newTrack:(metadb_handle_ptr)track {
    MV_ASSERT_MAIN_THREAD();
    if (_shutDown || g_mvShutDown.load()) return;
    [self mv_clearTrack];
    if (!track.is_valid()) {
        [self mv_dropPendingAnalysis];
        return;
    }

    double length = 0;
    try {
        _key = std::string(track->get_path()) + "|" + std::to_string(track->get_subsong_index());
        length = track->get_length();
    } catch (...) {
        _key.clear();
        [self mv_dropPendingAnalysis];
        return;
    }

    _reason = vj::gateTrack(_followOn, length);
    if (_reason != vj::TimerReason::Analysing) {
        [self mv_dropPendingAnalysis];
        return;
    }

    if (const vj::TrackMap *map = _cache.find(_key)) {
        [self mv_dropPendingAnalysis];
        [self mv_useMap:*map];
        return;
    }

    const uint64_t generation = _cache.beginRequest(_key);
    _requestTime = CACurrentMediaTime();
    NSString *key = [NSString stringWithUTF8String:_key.c_str()] ?: @"";
    NSString *path = [NSString stringWithUTF8String:track->get_path()] ?: @"";
    __weak MVStructureFollower *weakSelf = self;
    [[MVTrackAnalyzer shared] analyzePath:path
                                  subsong:track->get_subsong_index()
                                      key:key
                               completion:^(NSString *doneKey, std::shared_ptr<const vj::TrackMap> doneMap) {
                                   [weakSelf mv_finishGeneration:generation key:doneKey map:doneMap];
                               }];
}

// Cancels the running analysis; a result already on its way is rejected by
// the new generation.
- (void)mv_dropPendingAnalysis {
    [[MVTrackAnalyzer shared] cancel];
    _cache.beginRequest(_key);
}

- (void)mv_finishGeneration:(uint64_t)generation key:(NSString *)key map:(std::shared_ptr<const vj::TrackMap>)map {
    MV_ASSERT_MAIN_THREAD();
    if (_shutDown || g_mvShutDown.load()) return;
    const std::string k = key.UTF8String ?: "";
    if (!_cache.acceptResult(generation, k)) return;   // a skipped track's result
    const bool playing = !_key.empty() && k == _key && _followOn;
    if (!map) {
        if (playing) _reason = vj::TimerReason::AnalysisFailed;
        return;
    }
    _cache.put(k, *map);
    if (!playing) return;   // stopped since the request: cached for next time
    [self mv_useMap:*map];
}

// The playing track's map: a director when it has a steady kick.
- (void)mv_useMap:(const vj::TrackMap &)map {
    if (!map.steadyKick) {
        _reason = vj::TimerReason::NoSteadyKick;
        return;
    }
    [self mv_readSettings];   // also picks up "Dim flashing lights" changed without a notification
    const double position = [self mv_position];
    // No track-start blend while paused: it would fire on a still picture.
    const bool announce = position < vj::kAnnounceTrackStartSeconds && ![self mv_paused];
    _director = std::make_unique<vj::Director>(map, _settings, announce, position);
    _clamp.reset(position);
    _lastPosition = position;
    _reason = vj::TimerReason::None;
}

- (void)mv_seek:(double)seconds {
    MV_ASSERT_MAIN_THREAD();
    if (_shutDown || !_director) return;
    const double position = seconds + vj::kPositionOffsetSeconds;
    _director->noteSeek(position);
    _clamp.reset(position);
    _lastPosition = position;
}

// Stop clears the director; a running analysis still completes and is
// cached, but no director is made for it (the key no longer matches).
- (void)mv_stop {
    MV_ASSERT_MAIN_THREAD();
    if (_shutDown) return;
    [self mv_clearTrack];
}

#pragma mark - Settings

- (void)mv_readSettings {
    _settings.pace = vj::paceFromIndex((long)MVPace());
    _settings.flashBiggestDrop = MVFlashBiggestDrop();
    _settings.flashAllowed = !dimFlashingLights();
}

- (void)mv_configChanged:(NSNotification *)note {
    MV_ASSERT_MAIN_THREAD();
    if (_shutDown || g_mvShutDown.load()) return;
    [self mv_readSettings];
    if (_director) _director->setSettings(_settings);
    const BOOL follow = MVFollowStructure();
    if (follow == _followOn) return;
    _followOn = follow;
    if (follow) {
        [self mv_startNowPlaying];   // the playing track joins in mid-way
    } else {
        _director.reset();
        _clamp.clear();
        [self mv_dropPendingAnalysis];
        _reason = _key.empty() ? vj::TimerReason::NoTrack : vj::TimerReason::FollowingOff;
    }
}

@end
