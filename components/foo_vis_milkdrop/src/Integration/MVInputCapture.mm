//
//  MVInputCapture.mm
//  foo_vis_milkdrop
//

#import "MVInputCapture.h"
#import "MVConfig.h"
#import "MVInputDevices.h"
#import <AudioToolbox/AudioToolbox.h>
#import <CoreAudio/CoreAudio.h>
#import <QuartzCore/QuartzCore.h>
#include "../fb2k_sdk.h"
#include "../Core/AudioFeedCore.h"
#include "../Core/InputSourceCore.h"
#include <mach/mach_time.h>
#include <algorithm>
#include <memory>
#include <mutex>
#include <string>

namespace {

const size_t kMaxBufferedFrames = 8192;   // ~0.17 s at 48 kHz; older frames are dropped
const UInt32 kMinSliceFrames = 4096;
const UInt32 kMaxChannels = 8;

// Written by the I/O thread through try_lock only; read by any other thread under a normal lock.
struct SharedState {
    std::mutex lock;
    std::vector<float> buffer;   // interleaved stereo; capacity reserved on open so the I/O thread never allocates
    milk::SoundClock clock;
};

// Per open device; owned by the main thread, handed to the I/O thread as the callback's refCon.
struct IOContext {
    AudioUnit unit = nullptr;
    SharedState *shared = nullptr;
    double hostToSeconds = 0;     // mach host ticks -> seconds (the CACurrentMediaTime clock)
    UInt32 channels = 2;
    UInt32 maxFrames = 0;
    std::vector<float> render;    // maxFrames * channels, preallocated
    std::vector<float> stereo;    // capacity maxFrames * 2, preallocated
};

// Core Audio's I/O thread. Calls only: AudioUnitRender, std::fabs/log10 (peakDb), plain loops
// (downmixToStereo, resizing within reserved capacity), mach/CoreAudio time reads, std::mutex try_lock,
// vector insert/erase within reserved capacity. No Objective-C, no allocation, no logging, no blocking.
OSStatus inputCallback(void *refCon, AudioUnitRenderActionFlags *flags, const AudioTimeStamp *timeStamp, UInt32 bus,
                       UInt32 frames, AudioBufferList *) {
    IOContext *c = static_cast<IOContext *>(refCon);
    if (frames == 0 || frames > c->maxFrames) return noErr;

    AudioBufferList list;
    list.mNumberBuffers = 1;
    list.mBuffers[0].mNumberChannels = c->channels;
    list.mBuffers[0].mDataByteSize = frames * c->channels * (UInt32)sizeof(float);
    list.mBuffers[0].mData = c->render.data();
    const OSStatus status = AudioUnitRender(c->unit, flags, timeStamp, bus, frames, &list);
    if (status != noErr) return status;
    const float *data = static_cast<const float *>(list.mBuffers[0].mData);
    if (!data) return noErr;

    const double db = milk::peakDb(data, (size_t)frames * c->channels);
    milk::downmixToStereo(data, frames, c->channels, c->stereo);
    const double now = (timeStamp && (timeStamp->mFlags & kAudioTimeStampHostTimeValid) && timeStamp->mHostTime != 0)
                           ? (double)timeStamp->mHostTime * c->hostToSeconds
                           : CACurrentMediaTime();

    std::unique_lock<std::mutex> guard(c->shared->lock, std::try_to_lock);
    if (!guard.owns_lock()) return noErr;   // main thread is reading: drop this buffer
    c->shared->clock.note(now, db);
    std::vector<float> &buffer = c->shared->buffer;
    buffer.insert(buffer.end(), c->stereo.begin(), c->stereo.end());
    if (buffer.size() > kMaxBufferedFrames * 2)
        buffer.erase(buffer.begin(), buffer.end() - (ptrdiff_t)(kMaxBufferedFrames * 2));
    return noErr;
}

void logLine(const std::string &text) {
    FB2K_console_formatter() << "[MilkDrop Visualizer] " << text.c_str();
}

// True when the uid resolves to a device whose IsAlive reads 1 (a reloaded driver may carry a new AudioObjectID).
bool deviceIsAlive(NSString *uid) {
    AudioObjectPropertyAddress translate = {kAudioHardwarePropertyTranslateUIDToDevice, kAudioObjectPropertyScopeGlobal,
                                            kAudioObjectPropertyElementMain};
    CFStringRef uidRef = (__bridge CFStringRef)uid;
    AudioDeviceID device = kAudioObjectUnknown;
    UInt32 size = sizeof(device);
    if (AudioObjectGetPropertyData(kAudioObjectSystemObject, &translate, sizeof(uidRef), &uidRef, &size, &device) != noErr ||
        device == kAudioObjectUnknown)
        return false;
    UInt32 alive = 0;
    size = sizeof(alive);
    const AudioObjectPropertyAddress address = {kAudioDevicePropertyDeviceIsAlive, kAudioObjectPropertyScopeGlobal,
                                                kAudioObjectPropertyElementMain};
    return AudioObjectGetPropertyData(device, &address, 0, nullptr, &size, &alive) == noErr && alive != 0;
}

const AudioObjectPropertyAddress kAliveAddress = {
    kAudioDevicePropertyDeviceIsAlive, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain};

} // namespace

@implementation MVInputCapture {
    SharedState _state;
    std::unique_ptr<IOContext> _context;   // non-null while open

    BOOL _open;
    BOOL _shutDown;
    BOOL _accessRequestInFlight;
    BOOL _lastSounding;
    BOOL _notifyPending;
    NSString *_deadUID;        // device that stopped being alive; reopened once its uid resolves to a live device
    dispatch_source_t _deadTimer;   // 2 s retry while _deadUID is set (a returning device is not announced)

    NSString *_wantedUID;
    NSString *_wantedName;
    NSString *_openUID;
    NSString *_openName;
    AudioObjectID _openDeviceID;
    AudioObjectPropertyListenerBlock _aliveListener;
    dispatch_source_t _timer;
    id _devicesObserver;
    NSMutableSet<NSString *> *_logged;
}

@synthesize open = _open;

+ (instancetype)shared {
    static MVInputCapture *instance;
    static dispatch_once_t once;
    dispatch_once(&once, ^{ instance = [[MVInputCapture alloc] init]; });
    return instance;
}

- (instancetype)init {
    if ((self = [super init])) {
        _logged = [NSMutableSet set];
        _openDeviceID = kAudioObjectUnknown;
        if (g_mvShutDown.load()) {
            _shutDown = YES;   // quitting: inert, nothing opens
            return self;
        }
        __weak MVInputCapture *weakSelf = self;
        _devicesObserver = [[NSNotificationCenter defaultCenter]
            addObserverForName:MVInputDevicesDidChangeNotification
                        object:nil
                         queue:[NSOperationQueue mainQueue]
                    usingBlock:^(NSNotification *) { [weakSelf mv_reconcile]; }];
    }
    return self;
}

- (void)dealloc {
    _shutDown = YES;   // mv_close must not schedule a notification (weak reference to a deallocating object)
    [self mv_clearDead];
    [self mv_close];
}

#pragma mark - Public

- (void)setWantedUID:(NSString *)uid name:(NSString *)name {
    if (_shutDown || g_mvShutDown.load()) return;
    NSString *newUID = uid.length ? [uid copy] : nil;
    if (![newUID isEqualToString:_deadUID ?: @""]) [self mv_clearDead];
    _wantedUID = newUID;
    _wantedName = name.length ? [name copy] : nil;
    [self mv_reconcile];
}

- (BOOL)copyLatestStereoFrames:(std::vector<float> &)out frames:(size_t *)frames {
    std::lock_guard<std::mutex> g(_state.lock);
    out.assign(_state.buffer.begin(), _state.buffer.end());   // copy (not swap): the I/O buffer keeps its reserved capacity
    _state.buffer.clear();
    if (frames) *frames = out.size() / 2;
    return out.empty() ? NO : YES;
}

- (BOOL)sounding {
    std::lock_guard<std::mutex> g(_state.lock);
    return _state.clock.sounding(CACurrentMediaTime()) ? YES : NO;
}

- (double)secondsSinceStopped {
    std::lock_guard<std::mutex> g(_state.lock);
    return _state.clock.secondsSinceStopped(CACurrentMediaTime());
}

- (void)shutdown {
    if (_shutDown) return;
    _shutDown = YES;
    self.onStateChange = nil;
    [self mv_clearDead];
    if (_devicesObserver) {
        [[NSNotificationCenter defaultCenter] removeObserver:_devicesObserver];
        _devicesObserver = nil;
    }
    [self mv_close];
}

#pragma mark - Decisions

- (NSString *)mv_displayName {
    return _wantedName.length ? _wantedName : (_wantedUID ?: @"");
}

// Logs `text` once per kind and device for the session.
- (void)mv_logOnce:(NSString *)kind uid:(NSString *)uid text:(NSString *)text {
    NSString *key = [NSString stringWithFormat:@"%@|%@", kind, uid];
    if ([_logged containsObject:key]) return;
    [_logged addObject:key];
    logLine(std::string(text.UTF8String ?: ""));
}

// Brings the open device in line with the wanted one. Main thread; idempotent. Never calls onStateChange
// synchronously (see mv_notify), so nothing re-enters this method while it runs.
- (void)mv_reconcile {
    if (_shutDown || g_mvShutDown.load()) return;

    if (!_wantedUID) {   // nothing wanted: touch nothing else (not even MVInputDevices)
        [self mv_clearDead];
        [self mv_close];
        return;
    }
    MVInputDevices *devices = [MVInputDevices shared];

    if (_deadUID) {
        if ([_deadUID isEqualToString:_wantedUID] && !deviceIsAlive(_wantedUID)) {
            [self mv_logOnce:@"unavailable" uid:_wantedUID
                        text:[NSString stringWithFormat:@"Input device unavailable: %@", [self mv_displayName]]];
            return;   // stays closed; the retry timer or a device-list change tries again
        }
        if (![_deadUID isEqualToString:_wantedUID]) [self mv_clearDead];   // another device is wanted
        // else the dead device is alive again: try to open it; the dead state (and its retry) ends on success
    }

    if (_open && [_openUID isEqualToString:_wantedUID]) {
        NSString *name = _openName;
        if (![devices isAvailable:_wantedUID]) {
            [self mv_close];
            [self mv_logOnce:@"unavailable" uid:_wantedUID
                        text:[NSString stringWithFormat:@"Input device unavailable: %@", name]];
        } else if ([devices access] == milk::MicAccess::Denied) {
            [self mv_close];
            [self mv_logOnce:@"denied" uid:_wantedUID
                        text:[NSString stringWithFormat:@"Microphone access is off; can't listen to %@", name]];
        }
        return;   // same device already open: no-op
    }
    if (_open) [self mv_close];   // a different device was wanted

    if (_accessRequestInFlight) return;
    NSString *uid = _wantedUID;
    NSString *name = [self mv_displayName];
    if (![devices isAvailable:uid]) {
        [self mv_logOnce:@"unavailable" uid:uid text:[NSString stringWithFormat:@"Input device unavailable: %@", name]];
        return;
    }
    switch ([devices access]) {   // re-read every attempt: System Settings changes are not announced
        case milk::MicAccess::Denied:
            [self mv_logOnce:@"denied" uid:uid
                        text:[NSString stringWithFormat:@"Microphone access is off; can't listen to %@", name]];
            return;
        case milk::MicAccess::Unknown: {
            _accessRequestInFlight = YES;
            __weak MVInputCapture *weakSelf = self;
            [devices requestAccess:^(milk::MicAccess result) {
                MVInputCapture *strongSelf = weakSelf;
                if (!strongSelf) return;
                strongSelf->_accessRequestInFlight = NO;
                if (result != milk::MicAccess::Unknown) [strongSelf mv_reconcile];   // opens on Granted if still wanted
            }];
            return;
        }
        case milk::MicAccess::Granted:
            break;
    }
    [self mv_openUID:uid name:name];
}

// A device that stopped being alive may return without any announcement (driver reload, same uid and name):
// retry every 2 s while it is still wanted. Main thread.
- (void)mv_markDead:(NSString *)uid {
    [self mv_clearDead];
    _deadUID = [uid copy];
    __weak MVInputCapture *weakSelf = self;
    _deadTimer = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0, dispatch_get_main_queue());
    dispatch_source_set_timer(_deadTimer, dispatch_time(DISPATCH_TIME_NOW, 2 * NSEC_PER_SEC), 2 * NSEC_PER_SEC,
                              100 * NSEC_PER_MSEC);
    dispatch_source_set_event_handler(_deadTimer, ^{ [weakSelf mv_reconcile]; });
    dispatch_resume(_deadTimer);
}

- (void)mv_clearDead {
    if (_deadTimer) {
        dispatch_source_cancel(_deadTimer);
        _deadTimer = nil;
    }
    _deadUID = nil;
}

// Tells the owner about a state change on a later main-queue turn, coalesced, never from inside a transition
// (the handler may call setWantedUID: and must not re-enter an open or close in progress).
- (void)mv_notify {
    if (_notifyPending || _shutDown) return;
    _notifyPending = YES;
    __weak MVInputCapture *weakSelf = self;
    dispatch_async(dispatch_get_main_queue(), ^{
        MVInputCapture *strongSelf = weakSelf;
        if (!strongSelf) return;
        strongSelf->_notifyPending = NO;
        if (strongSelf->_shutDown || g_mvShutDown.load()) return;
        void (^handler)(void) = strongSelf.onStateChange;
        if (handler) handler();
    });
}

#pragma mark - Open and close

- (void)mv_openUID:(NSString *)uid name:(NSString *)name {
    if (_context || _open) [self mv_close];   // defensive: never two units

    OSStatus status = noErr;
    AudioUnit unit = nullptr;
    bool initialised = false;
    std::unique_ptr<IOContext> context(new IOContext());

    auto fail = [&](OSStatus error) {
        if (initialised) AudioUnitUninitialize(unit);
        if (unit) AudioComponentInstanceDispose(unit);
        [self mv_logOnce:@"open" uid:uid
                    text:[NSString stringWithFormat:@"Can't open input device %@ (error %d)", name, (int)error]];
    };

    // UID -> device
    AudioObjectPropertyAddress translate = {kAudioHardwarePropertyTranslateUIDToDevice, kAudioObjectPropertyScopeGlobal,
                                            kAudioObjectPropertyElementMain};
    CFStringRef uidRef = (__bridge CFStringRef)uid;
    AudioDeviceID device = kAudioObjectUnknown;
    UInt32 size = sizeof(device);
    status = AudioObjectGetPropertyData(kAudioObjectSystemObject, &translate, sizeof(uidRef), &uidRef, &size, &device);
    if (status != noErr || device == kAudioObjectUnknown) return fail(status != noErr ? status : kAudioHardwareBadDeviceError);

    // HAL input unit: input on element 1, output off on element 0
    AudioComponentDescription description = {kAudioUnitType_Output, kAudioUnitSubType_HALOutput,
                                             kAudioUnitManufacturer_Apple, 0, 0};
    AudioComponent component = AudioComponentFindNext(nullptr, &description);
    if (!component) return fail(kAudioUnitErr_InvalidProperty);
    status = AudioComponentInstanceNew(component, &unit);
    if (status != noErr) { unit = nullptr; return fail(status); }

    UInt32 on = 1, off = 0;
    status = AudioUnitSetProperty(unit, kAudioOutputUnitProperty_EnableIO, kAudioUnitScope_Input, 1, &on, sizeof(on));
    if (status != noErr) return fail(status);
    status = AudioUnitSetProperty(unit, kAudioOutputUnitProperty_EnableIO, kAudioUnitScope_Output, 0, &off, sizeof(off));
    if (status != noErr) return fail(status);
    status = AudioUnitSetProperty(unit, kAudioOutputUnitProperty_CurrentDevice, kAudioUnitScope_Global, 0, &device,
                                  sizeof(device));
    if (status != noErr) return fail(status);

    // Hardware format (input scope, element 1) -> client format (output scope, element 1)
    AudioStreamBasicDescription hardware = {};
    size = sizeof(hardware);
    status = AudioUnitGetProperty(unit, kAudioUnitProperty_StreamFormat, kAudioUnitScope_Input, 1, &hardware, &size);
    if (status != noErr) return fail(status);
    if (!(hardware.mSampleRate > 0)) return fail(kAudioUnitErr_FormatNotSupported);
    const UInt32 channels = std::min(std::max(hardware.mChannelsPerFrame, (UInt32)1), kMaxChannels);
    AudioStreamBasicDescription client = {};
    client.mSampleRate = hardware.mSampleRate;
    client.mFormatID = kAudioFormatLinearPCM;
    client.mFormatFlags = kAudioFormatFlagIsFloat | kAudioFormatFlagIsPacked;
    client.mFramesPerPacket = 1;
    client.mChannelsPerFrame = channels;
    client.mBitsPerChannel = 32;
    client.mBytesPerFrame = channels * (UInt32)sizeof(float);
    client.mBytesPerPacket = client.mBytesPerFrame;
    status = AudioUnitSetProperty(unit, kAudioUnitProperty_StreamFormat, kAudioUnitScope_Output, 1, &client, sizeof(client));
    if (status != noErr) return fail(status);

    context->unit = unit;
    context->shared = &_state;
    context->channels = channels;
    mach_timebase_info_data_t timebase = {};
    mach_timebase_info(&timebase);
    context->hostToSeconds = timebase.denom ? (double)timebase.numer / (double)timebase.denom * 1e-9 : 0;

    AURenderCallbackStruct callback = {inputCallback, context.get()};
    status = AudioUnitSetProperty(unit, kAudioOutputUnitProperty_SetInputCallback, kAudioUnitScope_Global, 0, &callback,
                                  sizeof(callback));
    if (status != noErr) return fail(status);

    status = AudioUnitInitialize(unit);
    if (status != noErr) return fail(status);
    initialised = true;

    UInt32 slice = 0;
    size = sizeof(slice);
    if (AudioUnitGetProperty(unit, kAudioUnitProperty_MaximumFramesPerSlice, kAudioUnitScope_Global, 0, &slice, &size) != noErr)
        slice = 0;
    context->maxFrames = std::max(slice, kMinSliceFrames);
    context->render.assign((size_t)context->maxFrames * channels, 0.0f);
    context->stereo.reserve((size_t)context->maxFrames * 2);
    {
        std::lock_guard<std::mutex> g(_state.lock);
        _state.buffer.clear();
        _state.buffer.reserve((kMaxBufferedFrames + context->maxFrames) * 2);
        _state.clock.reset();
    }

    status = AudioOutputUnitStart(unit);
    if (status != noErr) return fail(status);

    _context = std::move(context);
    _openDeviceID = device;
    _openUID = [uid copy];
    _openName = [name copy];
    _open = YES;
    _lastSounding = NO;
    [self mv_clearDead];

    __weak MVInputCapture *weakSelf = self;
    const AudioObjectID watched = device;
    _aliveListener = ^(UInt32, const AudioObjectPropertyAddress *) {
        dispatch_async(dispatch_get_main_queue(), ^{ [weakSelf mv_aliveChanged:watched]; });
    };
    if (AudioObjectAddPropertyListenerBlock(device, &kAliveAddress, MVCoreAudioListenerQueue(), _aliveListener) != noErr)
        _aliveListener = nil;

    _timer = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0, dispatch_get_main_queue());
    dispatch_source_set_timer(_timer, dispatch_time(DISPATCH_TIME_NOW, 100 * NSEC_PER_MSEC), 100 * NSEC_PER_MSEC,
                              10 * NSEC_PER_MSEC);
    dispatch_source_set_event_handler(_timer, ^{ [weakSelf mv_poll]; });
    dispatch_resume(_timer);

    [self mv_notify];
}

// Stops and disposes the unit; clears the buffer and the sound clock. Schedules onStateChange (mv_notify) if `open` changed.
- (void)mv_close {
    if (_timer) {
        dispatch_source_cancel(_timer);
        _timer = nil;
    }
    if (_aliveListener) {
        AudioObjectRemovePropertyListenerBlock(_openDeviceID, &kAliveAddress, MVCoreAudioListenerQueue(), _aliveListener);
        _aliveListener = nil;
    }
    if (_context) {
        AudioUnit unit = _context->unit;
        AudioOutputUnitStop(unit);
        AudioUnitUninitialize(unit);
        AudioComponentInstanceDispose(unit);   // no callback can run after this
        _context.reset();
    }
    {
        std::lock_guard<std::mutex> g(_state.lock);
        _state.buffer.clear();
        _state.clock.reset();
    }
    _openDeviceID = kAudioObjectUnknown;
    _openUID = nil;
    _openName = nil;
    _lastSounding = NO;
    const BOOL wasOpen = _open;
    _open = NO;
    if (wasOpen) [self mv_notify];
}

#pragma mark - Callbacks on the main thread

- (void)mv_poll {
    if (!_open || _shutDown || g_mvShutDown.load()) return;
    const BOOL now = [self sounding];
    if (now == _lastSounding) return;
    _lastSounding = now;
    [self mv_notify];
}

- (void)mv_aliveChanged:(AudioObjectID)device {
    if (_shutDown || g_mvShutDown.load() || !_open || device != _openDeviceID) return;
    UInt32 alive = 1;
    UInt32 size = sizeof(alive);
    if (AudioObjectGetPropertyData(device, &kAliveAddress, 0, nullptr, &size, &alive) == noErr && alive) return;
    NSString *uid = _openUID;
    NSString *name = _openName;
    [self mv_markDead:uid];
    [self mv_close];
    [self mv_logOnce:@"unavailable" uid:uid text:[NSString stringWithFormat:@"Input device unavailable: %@", name]];
}

@end
