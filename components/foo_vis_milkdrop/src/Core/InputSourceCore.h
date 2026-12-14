//
//  InputSourceCore.h
//  foo_vis_milkdrop
//
//  Decisions for listening to an input device while foobar2000 is idle: sound
//  detection, which source drives the view, when to open the device, and the
//  menu model (no SDK, no AppKit, no Core Audio).
//

#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <string>
#include <vector>

namespace milk {

constexpr double kInputSoundFloorDb = -60;     // peak dBFS of a buffer below which it is silence
constexpr double kInputQuietGraceSeconds = 1.0; // input counts as playing this long after the last sound

// Peak of |x| over all samples (interleaved channels together) in dBFS.
// -200 for empty, null or all-zero input; NaN samples are ignored.
inline double peakDb(const float *samples, size_t count) {
    if (!samples) return -200;
    float peak = 0;
    for (size_t i = 0; i < count; i++) {
        const float a = std::fabs(samples[i]);
        if (a > peak) peak = a; // false for NaN
    }
    if (!(peak > 0)) return -200;
    return 20.0 * std::log10((double)peak);
}

// When the input last had sound. Times are seconds on any monotonic clock.
struct SoundClock {
    void note(double now, double db) {
        if (db >= kInputSoundFloorDb) { lastSound_ = now; any_ = true; }
    }
    bool sounding(double now) const { return any_ && now - lastSound_ < kInputQuietGraceSeconds; }
    double secondsSinceStopped(double now) const {
        if (!any_) return 1e9;
        return sounding(now) ? 0 : now - (lastSound_ + kInputQuietGraceSeconds);
    }
    void reset() { any_ = false; lastSound_ = 0; }

private:
    double lastSound_ = 0;
    bool any_ = false;
};

enum class AudioSource { Playback, Input };

struct SourceInputs {
    bool playbackPlaying;
    double playbackSinceStopped;
    bool inputOpen;
    bool inputSounding;
    double inputSinceStopped;
};

struct Activity {
    AudioSource source;
    bool playing;
    double secondsSinceStopped;
};

// Which source drives the view. foobar2000 playback always wins; with the
// input closed this is exactly the playback state.
inline Activity activity(const SourceInputs &in) {
    if (in.playbackPlaying) return {AudioSource::Playback, true, 0};
    if (in.inputOpen)
        return {AudioSource::Input, in.inputSounding,
                in.inputSounding ? 0 : std::min(in.playbackSinceStopped, in.inputSinceStopped)};
    return {AudioSource::Playback, false, in.playbackSinceStopped};
}

inline bool shouldOpenInput(bool deviceChosen, bool deviceAvailable, bool accessDenied, bool viewCanDraw,
                            bool playbackPlaying) {
    return deviceChosen && deviceAvailable && !accessDenied && viewCanDraw && !playbackPlaying;
}

struct InputDevice {
    std::string uid, name;
};

enum class MicAccess { Unknown, Granted, Denied };

struct InputMenuItem {
    enum class Kind { Heading, Nothing, Device, Missing, AccessOff };
    Kind kind;
    std::string title, uid;
    bool checked, enabled;
};

inline bool hasDevice(const std::vector<InputDevice> &devices, const std::string &uid) {
    return std::any_of(devices.begin(), devices.end(), [&](const InputDevice &d) { return d.uid == uid; });
}

// Heading, Nothing, the devices, then the chosen device when it is gone, then
// the access item when access is denied and a device is chosen.
inline std::vector<InputMenuItem> inputMenu(const std::vector<InputDevice> &devices, const std::string &chosenUid,
                                            const std::string &chosenName, MicAccess access) {
    using K = InputMenuItem::Kind;
    std::vector<InputMenuItem> items;
    items.push_back({K::Heading, "When foobar2000 isn't playing, listen to:", "", false, false});
    items.push_back({K::Nothing, "Nothing", "", chosenUid.empty(), true});
    for (const InputDevice &d : devices) items.push_back({K::Device, d.name, d.uid, d.uid == chosenUid, true});
    if (!chosenUid.empty() && !hasDevice(devices, chosenUid))
        items.push_back({K::Missing, chosenName + " (unavailable)", "", true, false});
    if (access == MicAccess::Denied && !chosenUid.empty())
        items.push_back({K::AccessOff, "Microphone access is off. Open Privacy Settings\xE2\x80\xA6", "", false, true});
    return items;
}

inline std::string listenButtonTitle(const std::vector<InputDevice> &devices, const std::string &chosenUid,
                                     const std::string &chosenName, MicAccess access) {
    if (chosenUid.empty()) return "Listen: Nothing";
    if (access == MicAccess::Denied) return "Listen: microphone access off";
    for (const InputDevice &d : devices)
        if (d.uid == chosenUid) return "Listen: " + d.name;
    return "Listen: " + chosenName + " (unavailable)";
}

} // namespace milk
