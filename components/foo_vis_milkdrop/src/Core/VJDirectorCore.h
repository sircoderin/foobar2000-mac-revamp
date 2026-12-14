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
//   0. A gap of more than kMaxFrameGapSeconds since the last call, or any
//      backward jump, is an implicit noteSeek (nothing fires for what was
//      jumped over).
//   1. The first update after an announced track start: a long blend to a new
//      family, unless a drop lies fewer than 8 bars ahead (that drop then
//      starts the family).
//   2. A drop whose bar start lies in (lastPosition, position + hardCutLead]:
//      hard cut (the biggest drop says so; the view plays it as the drop
//      punch, asking with punchHardCutLead). Resets the last-change bar.
//   3. Intro or outro boundary on a 32-bar phrase, 8+ bars after the last
//      change: long blend.
//   4. Kick-stretch boundary on an 8-bar phrase, 8+ bars after the last
//      change: texture change when a texture bar snaps to it, else the cap on
//      a 16-bar boundary once the pace's cap has passed.
//   5. Rules 3-4 are skipped when a drop lies fewer than 8 bars ahead, so
//      blended changes keep the 8-bar minimum to drops too (drops themselves
//      are exempt).
//  The biggest-drop flash runs at most once per Director, only after update
//  has returned its hard cut.
//  Every rule number is a named constant below.
//

#pragma once

#include "TrackAnalysisCore.h"

#include <cstddef>
#include <utility>
#include <vector>

namespace vj {

// Analysis gates and timing (used by the integration).
constexpr double kAnalysisHoldoffSeconds = 5.0;   // while a track's analysis is pending, the timer is held off this long after the track starts
constexpr double kMaxAnalysedSeconds = 1200.0;    // longer files keep the timer
constexpr double kDecodeMarginSeconds = 60.0;     // a decode running past kMaxAnalysedSeconds + this gives up
constexpr double kPositionOffsetSeconds = 0.0;    // added to the playback position before asking the director
constexpr double kPositionJitterSeconds = 0.05;   // a smaller backward step in the reported position is held at the last one
constexpr double kAnnounceTrackStartSeconds = 10.0; // a director created before this position opens with the track-start blend
constexpr double kLongBlendSeconds = 8.0;         // blend length for longBlend decisions
constexpr double kMaxFrameGapSeconds = 0.5;       // a longer gap between updates (or going back) is a seek
constexpr int kLoadTimeAverageCount = 5;          // the hard-cut lead averages this many recent preset loads
constexpr double kInitialLoadSeconds = 0.03;      // the hard-cut lead before any load was timed
constexpr double kMaxHardCutLeadSeconds = 0.25;   // one very slow load (shader compile) never pulls cuts further ahead

// Drop punch (the projectM transition shader TransitionShaderBuiltInPunchGlsl330.frag
// in patches/projectm-4.1.8-soft-transitions.patch bakes these in; change both together).
constexpr double kPunchSeconds = 0.26;            // whole punch: lead-in on the old preset, then the settle on the new one
constexpr double kPunchLeadInSeconds = 0.06;      // old preset zooms out this long before the switch point (the kick)
constexpr float kPunchZoom = 0.08f;               // old shrinks to 1 - this; new starts at 1 + this and eases to 1
constexpr float kPunchBrightness = 0.15f;         // new starts at 1 + this brightness and eases to 1
constexpr float kPunchBlur = 0.10f;               // radial blur peak at the switch point (fraction of the distance to the centre)
constexpr double kMaxFrameLeadSeconds = 1.0 / 30; // the frame part of the punch lead never exceeds this (a stall or pause)

// Change rules.
constexpr int kMinBarsBetweenChanges = 8;
constexpr int kCapBars[3] = {64, 32, 16};          // by Pace: Calmer, Default, Busier
constexpr int kTextureSnapBars = 8;                // texture changes land on this phrase grid
static_assert(kTextureSnapBars == kPhraseBars, "textureSnapBar snaps to the analysis phrase grid");
constexpr int kTextureWindowBars = 4;              // ... from at most this far away
constexpr int kCapBoundaryBars = 16;
constexpr int kIntroOutroBoundaryBars = 32;
constexpr int kDropShadowBars = 8;                 // no boundary change fewer than this many bars before a drop
static_assert(kTextureDropShadowBeforeBars == kDropShadowBars && kTextureDropShadowAfterBars == kMinBarsBetweenChanges,
              "the analysis drops texture bars the director would hold");
constexpr int kStatusPhraseBars = 16;              // status().phrasePos counts within this phrase

// Overlay.
constexpr float kDimMax = 0.45f;                   // black overlay alpha at the end of a dimmed pause
constexpr int kDimMinPauseBars = 4;                // only pauses this long or longer dim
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

// Lead to ask the director with when drops play the punch: the load lead
// (LoadTimeAverage::seconds()), the punch lead-in, and the last measured frame
// interval (clamped to [0, kMaxFrameLeadSeconds]; NaN counts as 0). The
// director fires up to one frame late and the switch shows on the first frame
// rendered after it, so the extra frame keeps the switch point in
// (drop - one frame, drop] instead of after the drop.
constexpr double punchHardCutLead(double loadLead, double frameSeconds) {
    const double frame = !(frameSeconds > 0) ? 0.0 : frameSeconds < kMaxFrameLeadSeconds ? frameSeconds : kMaxFrameLeadSeconds;
    return loadLead + kPunchLeadInSeconds + frame;
}

namespace director_detail {
// Non-negative remainder.
inline int mod(int a, int m) { return ((a % m) + m) % m; }
}

// Moving average of the last kLoadTimeAverageCount preset load times
// (seconds): the hard-cut lead. kInitialLoadSeconds before the first sample,
// at most kMaxHardCutLeadSeconds. No allocation.
class LoadTimeAverage {
public:
    void add(double seconds) {
        if (!(seconds >= 0)) return;   // NaN or negative: ignored
        samples_[next_] = seconds;
        next_ = (next_ + 1) % kLoadTimeAverageCount;
        if (count_ < kLoadTimeAverageCount) count_++;
    }
    double seconds() const {
        if (count_ == 0) return kInitialLoadSeconds;
        double sum = 0;
        for (int i = 0; i < count_; i++) sum += samples_[i];
        const double avg = sum / count_;
        return avg < kMaxHardCutLeadSeconds ? avg : kMaxHardCutLeadSeconds;
    }
    int count() const { return count_; }

private:
    double samples_[kLoadTimeAverageCount] = {};
    int next_ = 0, count_ = 0;
};

class Director {
public:
    Director(TrackMap map, DirectorSettings s, bool announceTrackStart, double startPosition)
        : map_(std::move(map)), settings_(s), announce_(announceTrackStart), pendingStart_(announceTrackStart),
          lastPosition_(startPosition), lastChangeBar_(map_.barAt(startPosition)), fired_(map_.drops.size(), false) {
        markPassedDrops(startPosition);
    }

    // At most one decision per call. hardCutLead: seconds a hard cut is
    // issued ahead of its drop (the view passes punchHardCutLead: load time,
    // punch lead-in and one frame).
    Decision update(double position, double hardCutLead) {
        const bool jumped = position < lastPosition_ || position - lastPosition_ > kMaxFrameGapSeconds;
        if (jumped) noteSeek(position);
        const double last = lastPosition_;
        lastPosition_ = position;

        if (pendingStart_) {  // Rule 1
            pendingStart_ = false;
            const int bar = map_.barAt(position);
            const int near = dropWithin(bar, position, kMinBarsBetweenChanges);
            if (near < 0) {
                lastChangeBar_ = bar;
                return note(make(Action::Blend, Reason::TrackStart, bar, true, true));
            }
            familyDrop_ = near;  // the drop starts the family instead
        }
        if (jumped) return {};

        // Rule 2: the first unfired drop coming due.
        for (size_t i = 0; i < map_.drops.size(); i++) {
            if (fired_[i]) continue;
            const double at = map_.barStart(map_.drops[i].bar);
            if (!(last < at && at <= position + hardCutLead)) continue;
            fired_[i] = true;
            const bool biggest = (int)i == map_.biggestDrop;
            if (biggest && !flashUsed_) {
                flashUsed_ = true;
                flashAt_ = at;
                flashArmed_ = true;
            }
            // The first drop (the analysis's protected intro-end drop) starts
            // the family when no track start was announced.
            const bool family = (int)i == familyDrop_ || (!announce_ && i == 0);
            lastChangeBar_ = map_.drops[i].bar;
            return note(make(Action::HardCut, biggest ? Reason::BiggestDrop : Reason::Drop, map_.drops[i].bar, family));
        }

        // The latest boundary crossed since the last call.
        const int b = map_.barAt(position);
        if (b < 0 || !(map_.barStart(b) > last)) return {};
        if (b - lastChangeBar_ < kMinBarsBetweenChanges) return {};
        for (const Drop &drop : map_.drops)  // Rule 5
            if (drop.bar >= b && drop.bar - b < kDropShadowBars) return {};

        using director_detail::mod;
        const int phrase = b - map_.phraseOffset;
        Decision d;
        if (b < map_.introEndBar || b >= map_.outroStartBar) {  // Rule 3
            if (mod(phrase, kIntroOutroBoundaryBars) != 0) return {};
            d = make(Action::Blend, Reason::IntroOutro, b, false, true);
        } else {  // Rule 4
            if (mod(phrase, kTextureSnapBars) != 0) return {};
            if (textureSnapsTo(b)) d = make(Action::Blend, Reason::Texture, b);
            else if (mod(phrase, kCapBoundaryBars) == 0 && b - lastChangeBar_ >= capBars(settings_.pace))
                d = make(Action::Blend, Reason::Cap, b);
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
        if (flashArmed_ && settings_.flashBiggestDrop && settings_.flashAllowed) {
            const double dt = position - flashAt_;
            if (dt >= 0 && dt < kFlashSeconds) v.flash = (float)(kFlashPeak * (1 - dt / kFlashSeconds));
        }
        return v;
    }

    // The view calls this when it discards the biggest-drop cut (lock); the
    // flash stays used for this track.
    void cancelFlash() { flashArmed_ = false; }

    void noteManualChange(double position) { lastChangeBar_ = map_.barAt(position); }

    // Drops at or before the new position count as fired; later ones are
    // armed again (a seek backwards replays their cuts, not the flash).
    void noteSeek(double position) {
        markPassedDrops(position);
        lastPosition_ = position;
        lastChangeBar_ = map_.barAt(position);
        flashArmed_ = false;
    }

    void setSettings(DirectorSettings s) { settings_ = s; }

    // phrasePos: position in the 16-bar phrase (-1 before the first bar);
    // nextDropSeconds: time to the next drop after position, -1 when none.
    Status status(double position) const {
        Status st;
        st.bar = map_.barAt(position);
        st.phrasePos = st.bar >= 0 ? director_detail::mod(st.bar - map_.phraseOffset, kStatusPhraseBars) : -1;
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
    static Decision make(Action a, Reason r, int bar, bool newFamily = false, bool longBlend = false) {
        Decision d;
        d.action = a;
        d.reason = r;
        d.bar = bar;
        d.newFamily = newFamily;
        d.longBlend = longBlend;
        return d;
    }

    void markPassedDrops(double position) {
        for (size_t i = 0; i < map_.drops.size(); i++) fired_[i] = map_.barStart(map_.drops[i].bar) <= position;
    }

    // Index of the first unfired drop ahead of position fewer than `bars`
    // bars after `bar`; -1 when none.
    int dropWithin(int bar, double position, int bars) const {
        for (size_t i = 0; i < map_.drops.size(); i++)
            if (!fired_[i] && map_.barStart(map_.drops[i].bar) > position && map_.drops[i].bar - bar < bars)
                return (int)i;
        return -1;
    }

    // A texture bar whose nearest 8-bar boundary (ties: the later) is b; the
    // analysis checks texture bars at the same boundary (textureSnapBar).
    bool textureSnapsTo(int b) const {
        for (int t : map_.textureBars) {
            if (t - b > kTextureWindowBars || b - t > kTextureWindowBars) continue;
            if (textureSnapBar(t, map_.phraseOffset) == b) return true;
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
    int familyDrop_ = -1;      // drop that starts the family when the track start was skipped
    bool flashUsed_ = false;   // the flash is armed at most once per Director
    bool flashArmed_ = false;
    double flashAt_ = 0;       // bar start of the biggest drop, the visible cut time
};

} // namespace vj
