//
//  VJDirectorCore.h
//  foo_vis_milkdrop
//
//  Pure director for following the music's structure (no SDK, no AppKit, no
//  frameworks): given a TrackMap, the playback position (seconds into the
//  track, passed in) and the settings, decides per frame what happens:
//  nothing, a blended preset change, a hard cut on a drop, a new preset
//  family, plus the dim and flash overlay levels.
//
//  Rules (a boundary is the start of a bar b crossed since the last call,
//  lastPosition < barStart(b) <= position; only the latest crossed boundary
//  is evaluated; at most one decision per call, in this order):
//   1. The first update after an announced track start: a long blend to a new
//      family.
//   2. A drop whose bar start lies in (lastPosition, position + hardCutLead]:
//      hard cut (the biggest drop says so). Resets the last-change bar.
//   3. Intro or outro boundary on a 32-bar phrase, 8+ bars after the last
//      change: long blend.
//   4. Kick-stretch boundary on an 8-bar phrase, 8+ bars after the last
//      change: texture change when a texture bar snaps to it, else the cap on
//      a 16-bar boundary once the pace's cap has passed.
//   5. Rules 3-4 are skipped when a drop is within the next 4 bars.
//  Every rule number is a named constant below.
//

#pragma once

#include "TrackAnalysisCore.h"

#include <cstddef>
#include <utility>
#include <vector>

namespace vj {

// Analysis gates and timing (used by the integration).
constexpr double kAnalysisHoldoffSeconds = 5.0;   // a track must play this long before its analysis starts
constexpr double kMaxAnalysedSeconds = 1200.0;    // longer files keep the timer
constexpr double kPositionOffsetSeconds = 0.0;    // added to the playback position before asking the director
constexpr double kLongBlendSeconds = 8.0;         // blend length for longBlend decisions

// Change rules.
constexpr int kMinBarsBetweenChanges = 8;
constexpr int kCapBars[3] = {64, 32, 16};          // by Pace: Calmer, Default, Busier
constexpr int kTextureSnapBars = 8;                // texture changes land on this phrase grid
constexpr int kTextureWindowBars = 4;              // ... from at most this far away
constexpr int kCapBoundaryBars = 16;
constexpr int kIntroOutroBoundaryBars = 32;
constexpr int kDropShadowBars = 4;                 // no boundary change this close before a drop

// Overlay.
constexpr float kDimMax = 0.45f;                   // black overlay alpha at the end of a 2+ bar pause
constexpr int kDimMinPauseBars = kDropMinPauseBars;
constexpr float kFlashPeak = 0.6f;                 // white overlay alpha on the biggest drop
constexpr double kFlashSeconds = 0.2;

enum class Pace { Calmer, Default, Busier };
struct DirectorSettings { Pace pace = Pace::Default; bool flashBiggestDrop = true; bool flashAllowed = true; };
enum class Action { None, Blend, HardCut };
enum class Reason { None, TrackStart, IntroOutro, Texture, Cap, Drop, BiggestDrop };
struct Decision { Action action = Action::None; Reason reason = Reason::None; bool newFamily = false; bool longBlend = false; int bar = -1; };
struct Visual { float dim = 0; float flash = 0; };   // dim: black overlay alpha; flash: white overlay alpha
struct Status { int bar; int phrasePos; bool kick; double nextDropSeconds; Reason lastReason; Pace pace; };

constexpr int capBars(Pace p) {
    return p == Pace::Calmer ? kCapBars[0] : p == Pace::Busier ? kCapBars[2] : kCapBars[1];
}

inline const char *reasonName(Reason r) {
    switch (r) {
    case Reason::TrackStart: return "track start";
    case Reason::IntroOutro: return "intro/outro";
    case Reason::Texture: return "texture";
    case Reason::Cap: return "cap";
    case Reason::Drop: return "drop";
    case Reason::BiggestDrop: return "biggest drop";
    case Reason::None: break;
    }
    return "none";
}

namespace director_detail {
// Non-negative remainder.
inline int mod(int a, int m) { return ((a % m) + m) % m; }
}

class Director {
public:
    Director(TrackMap map, DirectorSettings s, bool announceTrackStart, double startPosition)
        : map_(std::move(map)), settings_(s), announce_(announceTrackStart), pendingStart_(announceTrackStart),
          lastPosition_(startPosition), lastChangeBar_(map_.barAt(startPosition)), fired_(map_.drops.size(), false) {
        for (size_t i = 0; i < map_.drops.size(); i++) fired_[i] = map_.barStart(map_.drops[i].bar) <= startPosition;
    }

    // At most one decision per call. hardCutLead: seconds a hard cut is
    // issued ahead of its drop (the measured preset-load time).
    Decision update(double position, double hardCutLead) {
        const double last = lastPosition_;
        lastPosition_ = position;

        if (pendingStart_) {
            pendingStart_ = false;
            Decision d;
            d.action = Action::Blend;
            d.reason = Reason::TrackStart;
            d.newFamily = true;
            d.longBlend = true;
            d.bar = map_.barAt(position);
            lastChangeBar_ = d.bar;
            return note(d);
        }

        // Rule 2: the first unfired drop coming due.
        for (size_t i = 0; i < map_.drops.size(); i++) {
            if (fired_[i]) continue;
            const double at = map_.barStart(map_.drops[i].bar);
            if (!(last < at && at <= position + hardCutLead)) continue;
            fired_[i] = true;
            Decision d;
            d.action = Action::HardCut;
            d.reason = (int)i == map_.biggestDrop ? Reason::BiggestDrop : Reason::Drop;
            d.newFamily = !announce_ && map_.drops[i].bar == map_.introEndBar;
            d.bar = map_.drops[i].bar;
            lastChangeBar_ = d.bar;
            return note(d);
        }

        // The latest boundary crossed since the last call.
        const int b = map_.barAt(position);
        if (b < 0 || !(map_.barStart(b) > last)) return {};
        if (b - lastChangeBar_ < kMinBarsBetweenChanges) return {};
        for (const Drop &drop : map_.drops)  // Rule 5
            if (drop.bar >= b && drop.bar - b <= kDropShadowBars) return {};

        using director_detail::mod;
        const int phrase = b - map_.phraseOffset;
        Decision d;
        d.action = Action::Blend;
        d.bar = b;
        if (b < map_.introEndBar || b >= map_.outroStartBar) {  // Rule 3
            if (mod(phrase, kIntroOutroBoundaryBars) != 0) return {};
            d.reason = Reason::IntroOutro;
            d.longBlend = true;
        } else {  // Rule 4
            if (mod(phrase, kTextureSnapBars) != 0) return {};
            if (textureSnapsTo(b)) d.reason = Reason::Texture;
            else if (mod(phrase, kCapBoundaryBars) == 0 && b - lastChangeBar_ >= capBars(settings_.pace))
                d.reason = Reason::Cap;
            else return {};
        }
        lastChangeBar_ = b;
        return note(d);
    }

    Visual visualAt(double position) const {
        Visual v;
        for (const Pause &p : map_.pauses) {
            if (p.bars < kDimMinPauseBars) continue;
            const double s = map_.barStart(p.startBar), e = map_.barStart(p.startBar + p.bars);
            if (position >= s && position < e && e > s) v.dim = (float)(kDimMax * (position - s) / (e - s));
        }
        if (settings_.flashBiggestDrop && settings_.flashAllowed && map_.biggestDrop >= 0 &&
            map_.biggestDrop < (int)map_.drops.size()) {
            const double dt = position - map_.barStart(map_.drops[(size_t)map_.biggestDrop].bar);
            if (dt >= 0 && dt < kFlashSeconds) v.flash = (float)(kFlashPeak * (1 - dt / kFlashSeconds));
        }
        return v;
    }

    void noteManualChange(double position) { lastChangeBar_ = map_.barAt(position); }

    // Drops before the new position count as fired; later ones are armed again
    // (a seek backwards replays them).
    void noteSeek(double position) {
        for (size_t i = 0; i < map_.drops.size(); i++) fired_[i] = map_.barStart(map_.drops[i].bar) < position;
        lastPosition_ = position;
        lastChangeBar_ = map_.barAt(position);
    }

    void setSettings(DirectorSettings s) { settings_ = s; }

    // phrasePos: position in the 16-bar phrase (-1 before the first bar);
    // nextDropSeconds: time to the next drop after position, -1 when none.
    Status status(double position) const {
        Status st;
        st.bar = map_.barAt(position);
        st.phrasePos = st.bar >= 0 ? director_detail::mod(st.bar - map_.phraseOffset, kCapBoundaryBars) : -1;
        st.kick = st.bar >= 0 && st.bar < (int)map_.kick.size() && map_.kick[(size_t)st.bar];
        st.nextDropSeconds = -1;
        for (const Drop &drop : map_.drops) {
            const double at = map_.barStart(drop.bar);
            if (at > position) {
                st.nextDropSeconds = at - position;
                break;
            }
        }
        st.lastReason = lastReason_;
        st.pace = settings_.pace;
        return st;
    }

    const TrackMap &map() const { return map_; }

private:
    // A texture bar whose nearest 8-bar boundary (ties: the later) is b.
    bool textureSnapsTo(int b) const {
        for (int t : map_.textureBars) {
            if (t - b > kTextureWindowBars || b - t > kTextureWindowBars) continue;
            const int r = director_detail::mod(t - map_.phraseOffset, kTextureSnapBars);
            const int nearest = 2 * r < kTextureSnapBars ? t - r : t - r + kTextureSnapBars;
            if (nearest == b) return true;
        }
        return false;
    }

    Decision note(const Decision &d) {
        lastReason_ = d.reason;
        return d;
    }

    TrackMap map_;
    DirectorSettings settings_;
    bool announce_, pendingStart_;
    double lastPosition_;
    int lastChangeBar_;
    std::vector<bool> fired_;
    Reason lastReason_ = Reason::None;
};

} // namespace vj
