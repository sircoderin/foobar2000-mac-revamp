//
//  SlowPresetCore.h
//  foo_vis_milkdrop
//
//  Slow-preset bookkeeping (no SDK, no AppKit, no Foundation): a per-preset draw
//  timer that turns Slow when steady frames average over budget, the overlay line,
//  and the stored list of slow presets (paths relative to the preset folder).
//

#pragma once

#include <algorithm>
#include <cstdio>
#include <deque>
#include <string>
#include <vector>

#include "PresetCycleCore.h"
#include "ShownStoreCore.h"

namespace milk {

constexpr double kSlowWarmupSeconds = 0.5;      // frames this soon after a preset load are ignored
constexpr double kSlowWindowSeconds = 2.0;      // steady drawing averaged for a verdict
constexpr double kSlowBudgetMs = 12.0;          // average draw time over this is slow
constexpr double kSlowSampleCapMs = 50.0;       // one frame counts at most this much (a stall is not a preset)
constexpr double kSlowMaxFrameGapSeconds = 0.1; // steady time one frame adds at most (pauses, hidden view)
constexpr double kSlowSkipDropMarginSeconds = 0.25; // a slow-preset skip this close to finishing before a drop's cut waits for the drop

enum class DrawVerdict { Unknown, Fine, Slow };

// Fed once per drawn frame. Averages the frames of the last kSlowWindowSeconds of
// steady drawing (gaps and unsteady stretches skipped) after the warm-up; Slow is
// sticky until reset().
class DrawTimer {
public:
    void reset(double nowSeconds) {
        start_ = nowSeconds;
        samples_.clear();
        sumMs_ = 0;
        sumSeconds_ = 0;
        lastCounted_ = false;
        slow_ = false;
    }

    // steady: no transition running, no resize this frame, render state Render.
    void add(double nowSeconds, double drawMs, bool steady) {
        if (!steady || nowSeconds - start_ < kSlowWarmupSeconds || !(drawMs >= 0)) {
            lastCounted_ = false;
            return;
        }
        const double dt = lastCounted_ ? std::min(std::max(nowSeconds - lastTime_, 0.0), kSlowMaxFrameGapSeconds) : 0.0;
        lastCounted_ = true;
        lastTime_ = nowSeconds;
        const double ms = std::min(drawMs, kSlowSampleCapMs);
        samples_.push_back({ms, dt});
        sumMs_ += ms;
        sumSeconds_ += dt;
        // Keep just enough of the newest frames to cover the window.
        while (samples_.size() > 1 && sumSeconds_ - samples_.front().seconds >= kSlowWindowSeconds) {
            sumMs_ -= samples_.front().ms;
            sumSeconds_ -= samples_.front().seconds;
            samples_.pop_front();
        }
        if (sumSeconds_ >= kSlowWindowSeconds && averageMs() > kSlowBudgetMs) slow_ = true;
    }

    DrawVerdict verdict() const {
        if (slow_) return DrawVerdict::Slow;
        return sumSeconds_ >= kSlowWindowSeconds ? DrawVerdict::Fine : DrawVerdict::Unknown;
    }

    // Average draw time of the frames in the window; -1 before the first counted frame.
    double averageMs() const { return samples_.empty() ? -1.0 : sumMs_ / (double)samples_.size(); }

private:
    struct Sample { double ms, seconds; };
    std::deque<Sample> samples_;
    double start_ = 0;
    double lastTime_ = 0;
    double sumMs_ = 0;
    double sumSeconds_ = 0;
    bool lastCounted_ = false;
    bool slow_ = false;
};

// "Draw: 6.2 ms", or "Draw: -" before a value (ms < 0).
inline std::string drawLine(double ms) {
    if (!(ms >= 0)) return "Draw: -";
    char buf[48];
    snprintf(buf, sizeof buf, "Draw: %.1f ms", ms);
    return buf;
}

// fullPath relative to the first of folders that holds it ("a/b.milk"); "" when none does.
// The view passes the symlink-resolved preset folder first (what the scan returns), then
// the folder as configured.
inline std::string presetPathInFolders(const std::string &fullPath, const std::vector<std::string> &folders) {
    for (const std::string &f : folders) {
        std::string rel = presetPathInFolder(fullPath, f);
        if (!rel.empty()) return rel;
    }
    return "";
}

// Newline-separated stored list -> entries in order, blank lines, CRs and duplicates dropped.
inline std::vector<std::string> parseSlowList(const std::string &stored) {
    std::vector<std::string> out;
    size_t pos = 0;
    while (pos <= stored.size()) {
        size_t nl = stored.find('\n', pos);
        if (nl == std::string::npos) nl = stored.size();
        std::string line = stored.substr(pos, nl - pos);
        while (!line.empty() && line.back() == '\r') line.pop_back();
        if (!line.empty() && std::find(out.begin(), out.end(), line) == out.end()) out.push_back(line);
        pos = nl + 1;
    }
    return out;
}

// The stored list with relPath appended; unchanged when it is empty, holds a line
// break or is already listed.
inline std::string addToSlowList(const std::string &stored, const std::string &relPath) {
    if (relPath.empty() || relPath.find_first_of("\r\n") != std::string::npos) return stored;
    std::vector<std::string> list = parseSlowList(stored);
    if (std::find(list.begin(), list.end(), relPath) != list.end()) return stored;
    list.push_back(relPath);
    std::string out;
    for (size_t i = 0; i < list.size(); i++) {
        if (i) out += '\n';
        out += list[i];
    }
    return out;
}

// Per preset path: listed as slow (by its path relative to the preset folder, see
// presetPathInFolders).
inline std::vector<bool> slowFlags(const std::vector<std::string> &paths, const std::vector<std::string> &folders,
                                   const std::vector<std::string> &slowList) {
    std::vector<bool> flags(paths.size(), false);
    if (slowList.empty()) return flags;
    for (size_t i = 0; i < paths.size(); i++) {
        const std::string rel = presetPathInFolders(paths[i], folders);
        flags[i] = !rel.empty() && std::find(slowList.begin(), slowList.end(), rel) != slowList.end();
    }
    return flags;
}

// a OR b, sized like a (a shorter or empty b counts as false).
inline std::vector<bool> combineExclusions(const std::vector<bool> &a, const std::vector<bool> &b) {
    std::vector<bool> out = a;
    for (size_t i = 0; i < out.size() && i < b.size(); i++) out[i] = out[i] || b[i];
    return out;
}

// Excludes missing-texture OR slow presets. When together they would leave nothing
// usable (setExcluded rejects that), the missing-texture flags alone apply, so broken
// presets never become pickable (also on a fresh cycle with no earlier flags).
inline size_t applyPresetExclusions(PresetCycle &cycle, const std::vector<bool> &missing,
                                    const std::vector<bool> &slow) {
    const std::vector<bool> combined = combineExclusions(missing, slow);
    const size_t n = cycle.setExcluded(combined);
    if (n > 0 || std::find(combined.begin(), combined.end(), true) == combined.end()) return n;
    return cycle.setExcluded(missing);
}

// While following the structure: whether a slow preset's skip should leave the
// change to the next drop. The skip blends for blendSeconds; the drop's cut is
// issued `lead` seconds early (punchHardCutLead) and force-finishes a running
// blend, so a skip that would not end with margin to spare is cut off with a
// visible jump. secondsToDrop < 0 (no drop ahead) never defers.
inline bool shouldDeferSlowSkip(double secondsToDrop, double blendSeconds, double lead) {
    if (!(secondsToDrop >= 0)) return false;
    return secondsToDrop < std::max(0.0, blendSeconds) + std::max(0.0, lead) + kSlowSkipDropMarginSeconds;
}

} // namespace milk
