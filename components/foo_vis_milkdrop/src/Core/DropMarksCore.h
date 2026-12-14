//
//  DropMarksCore.h
//  foo_vis_milkdrop
//
//  Pure logic for drop marks: the user presses M when they hear a drop and the
//  view appends "path<TAB>subsong<TAB>seconds" to milkdrop-drop-marks.tsv.
//  This header formats and parses those lines, formats m:ss, and matches marks
//  to the analysis' detected drops (Tools/track_map --marks). No SDK, no
//  Foundation; time is a parameter.
//

#pragma once

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace milk {

constexpr double kMarkMinGapSeconds = 1.0;        // presses closer than this to the last are ignored
constexpr const char *kMarksFileName = "milkdrop-drop-marks.tsv";

struct Mark {
    std::string path;
    int subsong = 0;
    double seconds = 0;
};

inline std::string formatMmSs(double seconds) {
    if (!(seconds > 0)) seconds = 0;
    const long s = (long)seconds;
    char buf[32];
    snprintf(buf, sizeof buf, "%ld:%02ld", s / 60, s % 60);
    return buf;
}

// "file:///a/b" -> "/a/b"; other paths are returned unchanged. Keeps one key per file
// whether the marks were written as URLs or native paths.
inline std::string stripFileScheme(const std::string &path) {
    static const std::string scheme = "file://";
    return path.compare(0, scheme.size(), scheme) == 0 ? path.substr(scheme.size()) : path;
}

// A path that fits the line format: not empty, no tab or newline.
inline bool markPathOk(const std::string &path) {
    return !path.empty() && path.find_first_of("\t\r\n") == std::string::npos;
}

// One line without the trailing newline.
inline std::string formatMarkLine(const std::string &path, int subsong, double seconds) {
    char tail[64];
    snprintf(tail, sizeof tail, "\t%d\t%.3f", subsong, seconds);
    return path + tail;
}

inline bool parseMarkLine(const std::string &lineIn, Mark &out) {
    std::string line = lineIn;
    while (!line.empty() && (line.back() == '\r' || line.back() == '\n')) line.pop_back();
    const size_t t2 = line.rfind('\t');
    if (t2 == std::string::npos || t2 == 0) return false;
    const size_t t1 = line.rfind('\t', t2 - 1);
    if (t1 == std::string::npos || t1 == 0) return false;
    const std::string sub = line.substr(t1 + 1, t2 - t1 - 1), sec = line.substr(t2 + 1);
    if (sub.empty() || sec.empty()) return false;
    char *end = nullptr;
    const long ss = strtol(sub.c_str(), &end, 10);
    if (*end != '\0' || ss < 0) return false;
    const double s = strtod(sec.c_str(), &end);
    if (*end != '\0' || !(s >= 0) || !std::isfinite(s)) return false;
    out.path = line.substr(0, t1);
    out.subsong = (int)ss;
    out.seconds = s;
    return true;
}

struct MarkMatch {
    std::vector<int> markDrop;     // per mark: index of the drop within one bar, or -1
    std::vector<char> dropMarked;  // per drop: some mark hit it
    int hits = 0, misses = 0, extraDrops = 0;
};

// A mark hits the nearest drop when it is within `barSeconds` of it. Marks that
// hit nothing are misses; drops no mark hit are extras.
inline MarkMatch matchMarks(const std::vector<double> &marks, const std::vector<double> &drops, double barSeconds) {
    MarkMatch r;
    r.markDrop.assign(marks.size(), -1);
    r.dropMarked.assign(drops.size(), 0);
    for (size_t i = 0; i < marks.size(); i++) {
        double best = barSeconds;
        for (size_t d = 0; d < drops.size(); d++) {
            const double dist = std::fabs(marks[i] - drops[d]);
            if (dist <= best) { best = dist; r.markDrop[i] = (int)d; }
        }
        if (r.markDrop[i] >= 0) { r.hits++; r.dropMarked[(size_t)r.markDrop[i]] = 1; }
        else r.misses++;
    }
    for (char c : r.dropMarked) if (!c) r.extraDrops++;
    return r;
}

} // namespace milk
