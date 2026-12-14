//
//  StructureFollowerCore.h
//  foo_vis_milkdrop
//
//  Pure helpers for MVStructureFollower (no SDK, no AppKit, no frameworks):
//  which tracks are analysed, why the timer runs, the jitter clamp on the
//  playback position and the debug overlay text.
//

#pragma once

#include "VJDirectorCore.h"

#include <cstdio>
#include <string>

namespace vj {

// Why the preset timer runs instead of the director (None: the director runs).
enum class TimerReason { None, FollowingOff, NoTrack, Stream, TooLong, Analysing, NoSteadyKick, AnalysisFailed };

// The gate for a new track: Analysing means "look the map up or analyse it".
// Unknown or non-positive length is a stream; longer than kMaxAnalysedSeconds
// keeps the timer.
inline TimerReason gateTrack(bool following, double lengthSeconds) {
    if (!following) return TimerReason::FollowingOff;
    if (!(lengthSeconds > 0)) return TimerReason::Stream;
    if (lengthSeconds > kMaxAnalysedSeconds) return TimerReason::TooLong;
    return TimerReason::Analysing;
}

// The timer is held off while analysis is pending, for kAnalysisHoldoffSeconds
// of playback after the request started.
inline bool holdingTimer(TimerReason reason, double secondsSinceRequest) {
    return reason == TimerReason::Analysing && secondsSinceRequest < kAnalysisHoldoffSeconds;
}

// Keeps the position handed to the director from stepping back by less than
// kPositionJitterSeconds (reporting jitter); larger backward steps pass (the
// director treats them as seeks).
class PositionClamp {
public:
    double apply(double position) {
        if (has_ && position < last_ && last_ - position < kPositionJitterSeconds) return last_;
        has_ = true;
        last_ = position;
        return position;
    }
    void reset(double position) {
        has_ = true;
        last_ = position;
    }
    void clear() { has_ = false; }
    bool has() const { return has_; }
    double last() const { return last_; }

private:
    bool has_ = false;
    double last_ = 0;
};

inline const char *paceName(Pace p) {
    return p == Pace::Calmer ? "calmer" : p == Pace::Busier ? "busier" : "default";
}

// 0 calmer, 1 default, 2 busier; anything else is the default.
inline Pace paceFromIndex(long index) {
    return index == 0 ? Pace::Calmer : index == 2 ? Pace::Busier : Pace::Default;
}

inline const char *timerText(TimerReason r) {
    switch (r) {
    case TimerReason::FollowingOff: return "Timer: following off";
    case TimerReason::NoTrack: return "Timer: nothing playing";
    case TimerReason::Stream: return "Timer: stream";
    case TimerReason::TooLong: return "Timer: longer than 20 min";
    case TimerReason::Analysing: return "Timer: analysing\xE2\x80\xA6";
    case TimerReason::NoSteadyKick: return "Timer: no steady kick";
    case TimerReason::AnalysisFailed: return "Timer: could not analyse";
    case TimerReason::None: break;
    }
    return "";
}

// "Preset load: 38 ms", or "Preset load: -" before the first load (ms < 0).
inline std::string loadLine(double ms) {
    if (!(ms >= 0)) return "Preset load: -";
    char buf[48];
    snprintf(buf, sizeof buf, "Preset load: %.0f ms", ms);
    return buf;
}

// The overlay while the director runs. Bars and phrase positions are shown
// 1-based; "-" before the first bar.
inline std::string statusText(const Status &st, double loadMs) {
    std::string out;
    char buf[96];
    if (st.bar >= 0)
        snprintf(buf, sizeof buf, "Bar %d \xC2\xB7 phrase %d/%d \xC2\xB7 kick %s", st.bar + 1, st.phrasePos + 1,
                 kStatusPhraseBars, st.kick ? "on" : "off");
    else
        snprintf(buf, sizeof buf, "Bar - \xC2\xB7 phrase -/%d \xC2\xB7 kick off", kStatusPhraseBars);
    out += buf;
    out += '\n';
    if (st.nextDropSeconds >= 0) {
        snprintf(buf, sizeof buf, "Next drop in %.1f s", st.nextDropSeconds);
        out += buf;
    } else {
        out += "No drop ahead";
    }
    out += '\n';
    out += "Last change: ";
    out += reasonName(st.lastReason);
    out += '\n';
    out += "Pace: ";
    out += paceName(st.pace);
    out += '\n';
    out += loadLine(loadMs);
    return out;
}

// The overlay while the timer runs.
inline std::string timerStatusText(TimerReason r, double loadMs) {
    return std::string(timerText(r)) + "\n" + loadLine(loadMs);
}

// The overlay while the timer runs from the idle input device.
inline std::string inputStatusText(const std::string &deviceName, double loadMs) {
    return "Timer: input device\nSource: " + deviceName + "\n" + loadLine(loadMs);
}

} // namespace vj
