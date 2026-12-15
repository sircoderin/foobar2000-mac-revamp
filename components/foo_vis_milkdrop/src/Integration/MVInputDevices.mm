//
//  MVInputDevices.mm
//  foo_vis_milkdrop
//

#import "MVInputDevices.h"
#import "MVConfig.h"
#import <AppKit/AppKit.h>
#import <AVFoundation/AVFoundation.h>
#import <CoreAudio/CoreAudio.h>
#include <algorithm>
#include <string>

NSString *const MVInputDevicesDidChangeNotification = @"MVInputDevicesDidChangeNotification";

dispatch_queue_t MVCoreAudioListenerQueue(void) {
    static dispatch_queue_t queue;
    static dispatch_once_t once;
    dispatch_once(&once, ^{ queue = dispatch_queue_create("foo_vis_milkdrop.coreaudio-listeners", DISPATCH_QUEUE_SERIAL); });
    return queue;
}

namespace {

const AudioObjectPropertyAddress kDevicesAddress = {
    kAudioHardwarePropertyDevices, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain};

// A CFString property of a device as UTF-8; empty when unreadable.
std::string stringProperty(AudioObjectID object, AudioObjectPropertySelector selector) {
    AudioObjectPropertyAddress address = {selector, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain};
    CFStringRef value = nullptr;
    UInt32 size = sizeof(value);
    if (AudioObjectGetPropertyData(object, &address, 0, nullptr, &size, &value) != noErr || !value) return {};
    NSString *s = (__bridge_transfer NSString *)value;
    return std::string(s.UTF8String ?: "");
}

// Input channels summed over the device's input-scope streams.
UInt32 inputChannelCount(AudioObjectID device) {
    AudioObjectPropertyAddress address = {kAudioDevicePropertyStreamConfiguration, kAudioObjectPropertyScopeInput,
                                          kAudioObjectPropertyElementMain};
    UInt32 size = 0;
    if (AudioObjectGetPropertyDataSize(device, &address, 0, nullptr, &size) != noErr || size < sizeof(AudioBufferList))
        return 0;
    std::vector<char> storage(size);
    auto *list = reinterpret_cast<AudioBufferList *>(storage.data());
    if (AudioObjectGetPropertyData(device, &address, 0, nullptr, &size, list) != noErr) return 0;
    UInt32 channels = 0;
    for (UInt32 i = 0; i < list->mNumberBuffers; i++) channels += list->mBuffers[i].mNumberChannels;
    return channels;
}

std::vector<milk::InputDevice> readDevices() {
    std::vector<milk::InputDevice> found;
    UInt32 size = 0;
    if (AudioObjectGetPropertyDataSize(kAudioObjectSystemObject, &kDevicesAddress, 0, nullptr, &size) != noErr || size == 0)
        return found;
    std::vector<AudioObjectID> ids(size / sizeof(AudioObjectID));
    if (AudioObjectGetPropertyData(kAudioObjectSystemObject, &kDevicesAddress, 0, nullptr, &size, ids.data()) != noErr)
        return found;
    ids.resize(size / sizeof(AudioObjectID));
    for (AudioObjectID id : ids) {
        if (inputChannelCount(id) == 0) continue;
        milk::InputDevice d;
        d.uid = stringProperty(id, kAudioDevicePropertyDeviceUID);
        d.name = stringProperty(id, kAudioObjectPropertyName);
        if (d.uid.empty() || d.name.empty()) continue;
        found.push_back(std::move(d));
    }
    std::stable_sort(found.begin(), found.end(), [](const milk::InputDevice &a, const milk::InputDevice &b) {
        NSString *an = [NSString stringWithUTF8String:a.name.c_str()] ?: @"";
        NSString *bn = [NSString stringWithUTF8String:b.name.c_str()] ?: @"";
        return [an caseInsensitiveCompare:bn] == NSOrderedAscending;
    });
    return found;
}

bool sameDevices(const std::vector<milk::InputDevice> &a, const std::vector<milk::InputDevice> &b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); i++)
        if (a[i].uid != b[i].uid || a[i].name != b[i].name) return false;
    return true;
}

milk::MicAccess currentAccess() {
    switch ([AVCaptureDevice authorizationStatusForMediaType:AVMediaTypeAudio]) {
        case AVAuthorizationStatusAuthorized: return milk::MicAccess::Granted;
        case AVAuthorizationStatusDenied:
        case AVAuthorizationStatusRestricted: return milk::MicAccess::Denied;
        case AVAuthorizationStatusNotDetermined: break;
    }
    return milk::MicAccess::Unknown;
}

void postDevicesChanged() {
    [[NSNotificationCenter defaultCenter] postNotificationName:MVInputDevicesDidChangeNotification object:nil];
}

} // namespace

@implementation MVInputDevices {
    std::vector<milk::InputDevice> _devices;
    AudioObjectPropertyListenerBlock _listener;
    id _activeObserver;           // app activation: System Settings changes of microphone access are not announced
    milk::MicAccess _lastAccess;  // the access state last seen (created, requested or re-read on activation)
    BOOL _shutDown;
}

+ (instancetype)shared {
    static MVInputDevices *instance;
    static dispatch_once_t once;
    dispatch_once(&once, ^{ instance = [[MVInputDevices alloc] init]; });
    return instance;
}

- (instancetype)init {
    if ((self = [super init])) {
        if (g_mvShutDown.load()) {
            _shutDown = YES;   // quitting: no listener, no Core Audio calls
            return self;
        }
        _devices = readDevices();
        _lastAccess = currentAccess();
        __weak MVInputDevices *weakSelf = self;
        _activeObserver = [[NSNotificationCenter defaultCenter]
            addObserverForName:NSApplicationDidBecomeActiveNotification
                        object:nil
                         queue:[NSOperationQueue mainQueue]
                    usingBlock:^(NSNotification *) { [weakSelf refreshAccess]; }];
        _listener = ^(UInt32, const AudioObjectPropertyAddress *) {
            dispatch_async(dispatch_get_main_queue(), ^{ [weakSelf refreshDevices]; });
        };
        if (AudioObjectAddPropertyListenerBlock(kAudioObjectSystemObject, &kDevicesAddress, MVCoreAudioListenerQueue(),
                                                _listener) != noErr)
            _listener = nil;
    }
    return self;
}

- (void)refreshDevices {
    if (_shutDown || g_mvShutDown.load()) return;
    std::vector<milk::InputDevice> fresh = readDevices();
    if (sameDevices(fresh, _devices)) return;
    _devices = std::move(fresh);
    postDevicesChanged();
}

// Coming back from System Settings: post when the access state changed while the app was in the background.
- (void)refreshAccess {
    if (_shutDown || g_mvShutDown.load()) return;
    const milk::MicAccess now = currentAccess();
    if (now == _lastAccess) return;
    _lastAccess = now;
    postDevicesChanged();
}

- (std::vector<milk::InputDevice>)devices {
    return _devices;
}

- (BOOL)isAvailable:(NSString *)uid {
    if (uid.length == 0) return NO;
    return milk::hasDevice(_devices, std::string(uid.UTF8String ?: ""));
}

- (milk::MicAccess)access {
    if (_shutDown || g_mvShutDown.load()) return milk::MicAccess::Unknown;
    return currentAccess();
}

- (void)requestAccess:(void (^)(milk::MicAccess))done {
    const milk::MicAccess before = [self access];
    if (before != milk::MicAccess::Unknown || _shutDown || g_mvShutDown.load()) {
        dispatch_async(dispatch_get_main_queue(), ^{ done(before); });
        return;
    }
    [AVCaptureDevice requestAccessForMediaType:AVMediaTypeAudio completionHandler:^(BOOL) {
        dispatch_async(dispatch_get_main_queue(), ^{
            const milk::MicAccess after = (self->_shutDown || g_mvShutDown.load()) ? before : currentAccess();
            if (!self->_shutDown) self->_lastAccess = after;
            if (after != before) postDevicesChanged();
            done(after);
        });
    }];
}

- (void)openPrivacySettings {
    NSURL *url = [NSURL URLWithString:@"x-apple.systempreferences:com.apple.preference.security?Privacy_Microphone"];
    if (url) [[NSWorkspace sharedWorkspace] openURL:url];
}

- (void)shutdown {
    if (_shutDown) return;
    _shutDown = YES;
    if (_activeObserver) {
        [[NSNotificationCenter defaultCenter] removeObserver:_activeObserver];
        _activeObserver = nil;
    }
    if (_listener) {
        AudioObjectRemovePropertyListenerBlock(kAudioObjectSystemObject, &kDevicesAddress, MVCoreAudioListenerQueue(),
                                               _listener);
        _listener = nil;
    }
}

@end
