//
//  PresetCycleCore.h
//  foo_vis_milkdrop
//
//  Pure preset ordering / cycling logic (no SDK, no AppKit).
//

#pragma once

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <random>
#include <string>
#include <vector>

namespace milk {

namespace detail {
inline std::string lowerCopy(const std::string &s) {
    std::string r = s;
    for (auto &ch : r) ch = (char)std::tolower((unsigned char)ch);
    return r;
}
inline bool hasPresetExt(const std::string &p) {
    std::string l = lowerCopy(p);
    auto ends = [&](const char *e) {
        size_t n = std::char_traits<char>::length(e);
        return l.size() >= n && l.compare(l.size() - n, n, e) == 0;
    };
    return ends(".milk") || ends(".prjm");
}
}

inline std::vector<std::string> sortPresetPaths(std::vector<std::string> paths) {
    paths.erase(std::remove_if(paths.begin(), paths.end(),
                               [](const std::string &p) { return !detail::hasPresetExt(p); }),
                paths.end());
    std::stable_sort(paths.begin(), paths.end(), [](const std::string &a, const std::string &b) {
        return detail::lowerCopy(a) < detail::lowerCopy(b);
    });
    return paths;
}

struct PresetCycle {
    explicit PresetCycle(std::vector<std::string> sortedPaths, uint32_t seed)
        : paths_(std::move(sortedPaths)), failed_(paths_.size(), false), loadFailed_(paths_.size(), false),
          shown_(paths_.size(), false), rng_(seed) {
        current_ = paths_.empty() ? -1 : 0;
        buildFolders();
    }

    bool empty() const { return paths_.empty(); }
    size_t size() const { return paths_.size(); }
    int current() const { return current_; }
    const std::string &pathAt(int idx) const { static const std::string none; return (idx >= 0 && idx < (int)paths_.size()) ? paths_[idx] : none; }
    // Jumps to idx (e.g. another view's preset on handover); false if out of range or failed.
    bool setCurrent(int idx) {
        if (idx < 0 || idx >= (int)paths_.size() || failed_[idx]) return false;
        current_ = idx;
        history_.clear();
        return true;
    }
    void setShuffle(bool on) { shuffle_ = on; history_.clear(); }
    // Similar mode: stay in the current preset's folder (its "style") until every
    // preset there has been shown, then move to a sibling folder before another one.
    void setSimilar(bool on) { similar_ = on; }
    bool similar() const { return similar_; }

    // Experimental: with similar on and bySettings set, next()/random() pick among the
    // kSettingsCandidates unshown presets whose features are nearest the current one
    // (same-folder presets get kSameFolderBonus off their distance), at random.
    // Falls back to folder mode until setFeatures() has been given a matching table.
    static constexpr size_t kSettingsCandidates = 5;
    static constexpr float kSameFolderBonus = 0.5f;
    void setSimilarBySettings(bool on) { bySettings_ = on; }
    bool similarBySettings() const { return bySettings_; }
    // table: size() x dims floats (row i = preset i); ignored when the size does not match.
    bool setFeatures(std::vector<float> table, size_t dims) {
        if (dims == 0 || table.size() != paths_.size() * dims) return false;
        features_ = std::move(table);
        dims_ = dims;
        return true;
    }
    bool hasFeatures() const { return dims_ > 0 && !paths_.empty(); }
    // Test hook: picks an index in [0, n) among the nearest candidates (default: rng).
    void setCandidateChooser(std::function<size_t(size_t)> chooser) { chooser_ = std::move(chooser); }
    size_t folderCount() const { return folders_.size(); }
    int folderOf(int idx) const { return (idx >= 0 && idx < (int)folderOf_.size()) ? folderOf_[idx] : -1; }
    // Groups are the top-level families: the parent directory of each preset's folder.
    size_t groupCount() const { return groupCount_; }
    int groupOfPreset(int idx) const { return (idx >= 0 && idx < (int)folderOf_.size()) ? groupOf_[folderOf_[idx]] : -1; }
    // Presets that must never be picked (missing textures, slow); skipped exactly like
    // failed ones. Replaces the previous flags, so re-applying a smaller set frees the
    // presets dropped from it (load failures stay failed). Ignored (returns 0, previous
    // flags kept) when it would leave nothing usable or the size does not match. Moves
    // the current index off an excluded preset. Returns the count.
    size_t setExcluded(const std::vector<bool> &flags) {
        if (flags.size() != paths_.size()) return 0;
        size_t count = 0;
        bool anyUsable = false;
        for (size_t i = 0; i < flags.size(); i++) {
            if (flags[i]) count++;
            else if (!loadFailed_[i]) anyUsable = true;
        }
        if (count > 0 && !anyUsable) return 0;
        if (count == 0) excluded_.clear();
        else excluded_ = flags;
        for (size_t i = 0; i < flags.size(); i++) failed_[i] = loadFailed_[i] || flags[i];
        if (current_ >= 0 && failed_[current_]) {
            int n = (int)paths_.size();
            for (int k = 1; k <= n; k++) {
                int idx = (current_ + k) % n;
                if (!failed_[idx]) { current_ = idx; break; }
            }
        }
        return count;
    }
    bool isExcluded(int idx) const { return idx >= 0 && idx < (int)excluded_.size() && excluded_[idx]; }

    // Shown set (persisted across restarts by the caller). Used by startPick(), similar
    // mode and shuffle/random picks; shownVersion() changes whenever the set does.
    std::vector<int> shownIndices() const {
        std::vector<int> r;
        for (int i = 0; i < (int)shown_.size(); i++) if (shown_[i]) r.push_back(i);
        return r;
    }
    bool setShown(const std::vector<bool> &flags) {
        if (flags.size() != paths_.size()) return false;
        shown_ = flags;
        shownVersion_++;
        return true;
    }
    bool isShown(int idx) const { return idx >= 0 && idx < (int)shown_.size() && shown_[idx]; }
    uint64_t shownVersion() const { return shownVersion_; }

    void setLocked(bool on) { locked_ = on; }
    bool locked() const { return locked_; }

    int next() {
        if (paths_.empty()) return -1;
        if (similar_) return bySettingsActive() ? pickBySettings() : pickSimilar();
        if (shuffle_) return pickRandom(true);
        return step(+1, true);
    }

    // Back: the history first in every mode (in sequential mode it holds only the
    // VJ's picks), then a step back in alphabetical order.
    int previous() {
        if (paths_.empty()) return -1;
        while (!history_.empty()) {
            int idx = history_.back();
            history_.pop_back();
            if (idx >= 0 && idx < (int)paths_.size() && !failed_[idx] && idx != current_) {
                current_ = idx;
                return current_;
            }
        }
        return step(-1, false);
    }

    int random() {
        if (paths_.empty()) return -1;
        if (similar_) return bySettingsActive() ? pickBySettings() : pickSimilar();
        return pickRandom(true);
    }

    // The first preset of a launch: never one shown before (a new run starts when all
    // were). Shuffle: random from the whole list regardless of similar mode; otherwise
    // the first unshown in alphabetical order. The placeholder current was never shown,
    // so it is a candidate like any other.
    int startPick() {
        auto collect = [&] {
            std::vector<int> c;
            for (int i = 0; i < (int)paths_.size(); i++)
                if (!failed_[i] && !shown_[i]) c.push_back(i);
            return c;
        };
        std::vector<int> cands = collect();
        if (cands.empty()) {
            std::fill(shown_.begin(), shown_.end(), false);
            shownVersion_++;
            cands = collect();
        }
        if (cands.empty()) return -1;
        size_t k = 0;
        if (shuffle_) {
            std::uniform_int_distribution<size_t> d(0, cands.size() - 1);
            k = d(rng_);
        }
        current_ = cands[k];
        history_.clear();
        markShown(current_);
        return current_;
    }

    // Moves to a usable preset in a different group than the current one (a new family
    // for a new track). Prefers groups with unshown presets: random when shuffling,
    // otherwise the next group in alphabetical order. One group: same as next(). No
    // other usable group: same as nextInSameGroup().
    int nextInOtherGroup() {
        if (paths_.empty()) return -1;
        if (groupCount_ < 2) return next();
        markShown(current_);
        int g = current_ >= 0 ? groupOfPreset(current_) : -1;
        int other = pickOtherGroup(g);
        if (other < 0) {
            // Everything shown: start a new run, moving on rather than repeating this group.
            resetShown();
            other = pickOtherGroup(g);
        }
        int idx = -1;
        if (other >= 0) {
            for (int f = 0; f < (int)folders_.size() && idx < 0; f++)
                if (groupOf_[f] == other && folderHasUnshown(f)) idx = pickInFolder(f);
        }
        // No other group is usable: change within this one rather than reload the preset showing.
        if (idx < 0) return nextInSameGroup();
        if (current_ >= 0) pushHistory(current_);
        current_ = idx;
        markShown(idx);
        return current_;
    }

    // The VJ's pick within the current family: a random preset of the current group,
    // preferring another subfolder than the current preset's, then the same subfolder.
    // Never the current, failed or excluded presets; prefers unshown ones, starting a new
    // run for the group alone when all of it was shown. A group with no other preset:
    // any other preset (as random() without similar mode). Ignores shuffle and similar.
    int nextInSameGroup() {
        if (paths_.empty()) return -1;
        markShown(current_);
        const int g = current_ >= 0 ? groupOfPreset(current_) : -1;
        const int f = folderOf(current_);
        auto pickInGroup = [&] {
            int idx = pickAmong(usableWhere([&](int i) { return groupOfPreset(i) == g && folderOf_[i] != f; }));
            if (idx < 0) idx = pickAmong(usableWhere([&](int i) { return groupOfPreset(i) == g; }));
            return idx;
        };
        int idx = g >= 0 ? pickInGroup() : -1;
        if (idx < 0 && g >= 0) {
            // The whole group was shown: a new run for this group, other groups untouched.
            for (int i = 0; i < (int)paths_.size(); i++)
                if (groupOfPreset(i) == g && i != current_ && shown_[i]) { shown_[i] = false; shownVersion_++; }
            idx = pickInGroup();
        }
        if (idx < 0) return pickRandom(true, false);
        if (current_ >= 0) pushHistory(current_);
        current_ = idx;
        markShown(idx);
        return current_;
    }

    // Makes the next usable preset after idx current (idx itself when it is the only one),
    // without marking anything failed. -1 when idx is out of range or nothing is usable.
    int stepToUsable(int idx) {
        int n = (int)paths_.size();
        if (idx < 0 || idx >= n) return -1;
        for (int k = 1; k <= n; k++) {
            int i = (idx + k) % n;
            if (!failed_[i]) {
                current_ = i;
                history_.clear();
                return current_;
            }
        }
        return -1;
    }

    // Marks failedIndex as failed and moves to the next non-failed index after it.
    int skipFailed(int failedIndex) {
        if (failedIndex >= 0 && failedIndex < (int)paths_.size()) failed_[failedIndex] = loadFailed_[failedIndex] = true;
        if (paths_.empty()) return -1;
        int n = (int)paths_.size();
        int start = (failedIndex >= 0 && failedIndex < n) ? failedIndex : (current_ < 0 ? 0 : current_);
        for (int i = 1; i <= n; i++) {
            int idx = (((start + i) % n) + n) % n;
            if (!failed_[idx]) {
                current_ = idx;
                return current_;
            }
        }
        return -1;
    }

    bool shouldAutoAdvance(double secondsOnPreset, double intervalSeconds) const {
        if (locked_ || paths_.empty() || intervalSeconds <= 0) return false;
        return secondsOnPreset >= intervalSeconds;
    }

    int indexOf(const std::string &path) const {
        for (size_t i = 0; i < paths_.size(); i++)
            if (paths_[i] == path) return (int)i;
        return -1;
    }

private:
    // Walks in order whatever was shown, but marks what it leaves and reaches, so the
    // next launch's startPick() continues after them.
    int step(int dir, bool recordHistory) {
        int n = (int)paths_.size();
        int start = current_ < 0 ? 0 : current_;
        for (int i = 1; i <= n; i++) {
            int idx = (((start + dir * i) % n) + n) % n;
            if (!failed_[idx]) {
                if (recordHistory && shuffle_) pushHistory(current_);
                markShown(current_);
                current_ = idx;
                markShown(idx);
                return current_;
            }
        }
        return -1;
    }

    // Prefers presets not shown yet; when all are, starts a new run.
    int pickRandom(bool recordHistory, bool currentWasShown = true) {
        if (currentWasShown) markShown(current_);
        auto any = [](int) { return true; };
        std::vector<int> cands = usableWhere(any);
        if (cands.empty()) { resetShown(); cands = usableWhere(any); }
        if (cands.empty()) {
            // Only the current (or nothing) is usable.
            if (current_ >= 0 && !failed_[current_]) return current_;
            return -1;
        }
        int idx = pickAmong(cands);
        if (recordHistory && current_ >= 0) pushHistory(current_);
        current_ = idx;
        markShown(idx);
        return current_;
    }

    void markShown(int idx) {
        if (idx >= 0 && idx < (int)shown_.size() && !shown_[idx]) { shown_[idx] = true; shownVersion_++; }
    }
    // New run: everything unshown except the current preset.
    void resetShown() {
        std::fill(shown_.begin(), shown_.end(), false);
        if (current_ >= 0 && current_ < (int)shown_.size()) shown_[current_] = true;
        shownVersion_++;
    }

    static constexpr size_t kMaxHistory = 1000;
    void pushHistory(int idx) {
        if (history_.size() >= kMaxHistory) history_.erase(history_.begin(), history_.begin() + (history_.size() - kMaxHistory + 1));
        history_.push_back(idx);
    }

    static std::string parentDir(const std::string &p) {
        size_t s = p.find_last_of('/');
        return s == std::string::npos ? std::string() : p.substr(0, s);
    }

    // Folder ids follow first appearance in the sorted list, i.e. alphabetical order.
    void buildFolders() {
        std::vector<std::string> folderPaths, groupPaths;
        folderOf_.resize(paths_.size());
        for (size_t i = 0; i < paths_.size(); i++) {
            std::string dir = parentDir(paths_[i]);
            int id = -1;
            for (int f = (int)folderPaths.size() - 1; f >= 0; f--)
                if (folderPaths[f] == dir) { id = f; break; }
            if (id < 0) {
                id = (int)folderPaths.size();
                folderPaths.push_back(dir);
                folders_.emplace_back();
                std::string group = parentDir(dir);
                int g = -1;
                for (int k = 0; k < (int)groupPaths.size(); k++)
                    if (groupPaths[k] == group) { g = k; break; }
                if (g < 0) { g = (int)groupPaths.size(); groupPaths.push_back(group); }
                groupOf_.push_back(g);
            }
            folderOf_[i] = id;
            folders_[id].push_back((int)i);
        }
        groupCount_ = groupPaths.size();
    }

    bool usable(int i) const { return !failed_[i] && !shown_[i] && i != current_; }

    // Usable presets (see usable()) that also pass `keep`, in index order.
    template <class Keep> std::vector<int> usableWhere(Keep keep) const {
        std::vector<int> r;
        for (int i = 0; i < (int)paths_.size(); i++)
            if (usable(i) && keep(i)) r.push_back(i);
        return r;
    }
    // A random element of cands; -1 when empty.
    int pickAmong(const std::vector<int> &cands) {
        if (cands.empty()) return -1;
        std::uniform_int_distribution<size_t> d(0, cands.size() - 1);
        return cands[d(rng_)];
    }

    bool folderHasUnshown(int f) const {
        for (int i : folders_[f]) if (usable(i)) return true;
        return false;
    }

    // Another folder with unshown presets: siblings (same parent) first, then any.
    // Random choice when shuffling, otherwise the next one in alphabetical order.
    int pickOtherFolder(int from) {
        int nf = (int)folders_.size();
        for (int pass = 0; pass < 2; pass++) {
            std::vector<int> cands;
            for (int k = 1; k < nf; k++) {
                int f = (from + k) % nf;
                if (pass == 0 && groupOf_[f] != groupOf_[from]) continue;
                if (folderHasUnshown(f)) cands.push_back(f);
            }
            if (cands.empty()) continue;
            if (!shuffle_) return cands.front();
            std::uniform_int_distribution<size_t> d(0, cands.size() - 1);
            return cands[d(rng_)];
        }
        return -1;
    }

    // A group other than `from` with unshown presets: random when shuffling, otherwise
    // the next one in alphabetical order (wrapping).
    int pickOtherGroup(int from) {
        int ng = (int)groupCount_;
        std::vector<int> cands;
        for (int k = 1; k < ng; k++) {
            int g = (from + k + ng) % ng;
            for (int f = 0; f < (int)folders_.size(); f++)
                if (groupOf_[f] == g && folderHasUnshown(f)) { cands.push_back(g); break; }
        }
        if (cands.empty()) return -1;
        if (!shuffle_) return cands.front();
        std::uniform_int_distribution<size_t> d(0, cands.size() - 1);
        return cands[d(rng_)];
    }

    int pickInFolder(int f) {
        std::vector<int> cands;
        const auto &m = folders_[f];
        if (!shuffle_ && folderOf(current_) == f) {
            // Alphabetical: continue after the current preset, wrapping.
            size_t pos = 0;
            for (size_t k = 0; k < m.size(); k++) if (m[k] == current_) { pos = k; break; }
            for (size_t k = 1; k <= m.size(); k++) {
                int i = m[(pos + k) % m.size()];
                if (usable(i)) return i;
            }
            return -1;
        }
        for (int i : m) if (usable(i)) cands.push_back(i);
        if (cands.empty()) return -1;
        if (!shuffle_) return cands.front();
        std::uniform_int_distribution<size_t> d(0, cands.size() - 1);
        return cands[d(rng_)];
    }

    int pickSimilar() {
        markShown(current_);
        int f = current_ >= 0 ? folderOf_[current_] : 0;
        int idx = pickInFolder(f);
        if (idx < 0) {
            int other = pickOtherFolder(f);
            if (other < 0) {
                // Everything shown: start a new run, moving on rather than repeating this folder.
                resetShown();
                other = pickOtherFolder(f);
            }
            idx = other >= 0 ? pickInFolder(other) : pickInFolder(f);
        }
        if (idx < 0) {
            if (current_ >= 0 && !failed_[current_]) return current_;
            return -1;
        }
        if (current_ >= 0) pushHistory(current_);
        current_ = idx;
        markShown(idx);
        return current_;
    }

    bool bySettingsActive() const { return bySettings_ && hasFeatures() && current_ >= 0; }

    float settingsDistance(int a, int b) const {
        const float *pa = &features_[(size_t)a * dims_], *pb = &features_[(size_t)b * dims_];
        float d = 0;
        for (size_t k = 0; k < dims_; k++) { float t = pa[k] - pb[k]; d += t * t; }
        if (folderOf_[a] == folderOf_[b]) d -= kSameFolderBonus;
        return d;
    }

    int pickBySettings() {
        markShown(current_);
        std::vector<std::pair<float, int>> cands;
        auto collect = [&] {
            cands.clear();
            for (int i = 0; i < (int)paths_.size(); i++)
                if (usable(i)) cands.push_back({settingsDistance(current_, i), i});
        };
        collect();
        if (cands.empty()) {
            // Everything shown: start a new run.
            resetShown();
            collect();
        }
        if (cands.empty()) return failed_[current_] ? -1 : current_;
        size_t k = std::min(kSettingsCandidates, cands.size());
        std::partial_sort(cands.begin(), cands.begin() + (long)k, cands.end());
        size_t pick = 0;
        if (chooser_) pick = std::min(chooser_(k), k - 1);
        else { std::uniform_int_distribution<size_t> d(0, k - 1); pick = d(rng_); }
        int idx = cands[pick].second;
        pushHistory(current_);
        current_ = idx;
        markShown(idx);
        return current_;
    }

    std::vector<std::string> paths_;
    std::vector<bool> failed_;                // load failures and excluded presets
    std::vector<bool> excluded_;              // setExcluded() flags (empty when none)
    std::vector<bool> loadFailed_;            // load failures only (skipFailed)
    std::vector<bool> shown_;
    std::vector<int> history_;
    std::vector<int> folderOf_;               // preset -> folder id
    std::vector<std::vector<int>> folders_;   // folder id -> preset indices (alphabetical)
    std::vector<int> groupOf_;                // folder id -> parent-folder id
    size_t groupCount_ = 0;
    std::mt19937 rng_;
    int current_ = -1;
    bool shuffle_ = false;
    bool similar_ = false;
    bool bySettings_ = false;
    uint64_t shownVersion_ = 0;
    bool locked_ = false;
    std::vector<float> features_;             // paths_.size() x dims_ (empty until loaded)
    size_t dims_ = 0;
    std::function<size_t(size_t)> chooser_;
};

} // namespace milk
