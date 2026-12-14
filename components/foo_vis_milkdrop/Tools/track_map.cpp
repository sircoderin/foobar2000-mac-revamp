//
//  track_map.cpp
//  foo_vis_milkdrop developer tool (not part of the Xcode project or the release)
//
//  Runs the component's own track analysis (vj::analyzeTrack from
//  src/Core/TrackAnalysisCore.h) on decoded audio and prints the TrackMap:
//  BPM, bars, intro and outro, drops with strength, the biggest drop, texture
//  bars, steady kick, and a one-character-per-bar line for tuning by ear.
//
//  Input: mono 32-bit float samples at 22050 Hz on stdin (Tools/track_map.sh
//  decodes with ffmpeg), so analyzeTrack runs at decimation factor 1.
//  Usage: track_map <label> < samples.f32
//
//  Drop marks (the M key, src/Integration/MVDropMarks.mm), driven by track_map.sh --marks:
//    track_map --marks-paths <marks>                 print the marked paths (subsong 0), one per line
//    track_map --marks <marks> <path> <totals> < f32 compare that track's marks with its detected drops
//    track_map --marks-totals <totals>               print the totals over all tracks
//
//  The per-bar highs density and the "quiet" mark are computed here from the
//  same band energies the analysis uses (analysis_detail::computeFrames); the
//  TrackMap itself carries only kick per bar.
//

#include "Core/DropMarksCore.h"
#include "Core/TrackAnalysisCore.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <set>
#include <string>
#include <vector>

namespace {

constexpr double kRate = 22050;          // must give decimationFactor() == 1
constexpr int kBarsPerRow = 64;
constexpr double kQuietDb = 20;          // a no-kick bar this far below the 90th-percentile bar level prints as '.'
constexpr double kHighsLowerQ = 1.0 / 3, kHighsUpperQ = 2.0 / 3;  // highs density tertiles over the kick bars

std::vector<float> readStdin() {
    std::vector<float> samples;
    float buf[8192];
    size_t got;
    while ((got = fread(buf, sizeof(float), sizeof buf / sizeof buf[0], stdin)) > 0)
        samples.insert(samples.end(), buf, buf + got);
    return samples;
}

// Mean dB of a band over the analysis frames of each bar.
std::vector<double> barLevels(const vj::TrackMap &map, const std::vector<float> &band, double fps) {
    using vj::analysis_detail::toDb;
    const int n = (int)map.barStarts.size();
    std::vector<double> out(n, toDb(0));
    for (int b = 0; b < n; b++) {
        long from = (long)std::ceil(map.barStart(b) * fps), to = (long)std::ceil(map.barStart(b + 1) * fps);
        from = std::max(0L, std::min(from, (long)band.size() - 1));
        to = std::max(from + 1, std::min(to, (long)band.size()));
        double e = 0;
        for (long f = from; f < to; f++) e += band[(size_t)f];
        out[b] = toDb(e / (double)(to - from));
    }
    return out;
}

std::string mmss(double s) {
    char buf[16];
    snprintf(buf, sizeof buf, "%d:%02d", (int)s / 60, (int)s % 60);
    return buf;
}

// Paths come back without a file:// scheme. `malformed` counts the lines that don't parse.
std::vector<milk::Mark> readMarks(const char *file, int *malformed = nullptr) {
    std::vector<milk::Mark> marks;
    std::ifstream in(file);
    std::string line;
    while (std::getline(in, line)) {
        if (line.empty() || line == "\r") continue;
        milk::Mark m;
        if (milk::parseMarkLine(line, m)) {
            m.path = milk::stripFileScheme(m.path);
            marks.push_back(m);
        } else if (malformed) {
            (*malformed)++;
        }
    }
    return marks;
}

int marksPaths(const char *file) {
    std::ifstream probe(file);
    if (!probe) {
        fprintf(stderr, "track_map: cannot read %s\n", file);
        return 1;
    }
    std::set<std::string> paths, skipped;
    int malformed = 0;
    for (const milk::Mark &m : readMarks(file, &malformed)) (m.subsong == 0 ? paths : skipped).insert(m.path);
    for (const std::string &p : skipped)
        fprintf(stderr, "note: ignoring marks on subsong > 0 of %s\n", p.c_str());
    if (malformed) fprintf(stderr, "note: skipped %d malformed line%s\n", malformed, malformed == 1 ? "" : "s");
    for (const std::string &p : paths) printf("%s\n", p.c_str());
    return 0;
}

int marksTotals(const char *file) {
    std::ifstream in(file);
    int marks = 0, hits = 0, misses = 0, extra = 0, tracks = 0, a, b, c, d;
    while (in >> a >> b >> c >> d) { marks += a; hits += b; misses += c; extra += d; tracks++; }
    printf("TOTALS: %d tracks, %d marks, %d hits, %d misses, %d extra drops\n", tracks, marks, hits, misses, extra);
    return 0;
}

// Marks of one track against the detected drops; a hit is a mark within one bar of a drop.
int marksForTrack(const char *marksFile, const char *path, const char *totalsFile) {
    using namespace vj;
    std::vector<double> marks;
    for (const milk::Mark &m : readMarks(marksFile))
        if (m.subsong == 0 && m.path == milk::stripFileScheme(path)) marks.push_back(m.seconds);
    std::sort(marks.begin(), marks.end());
    printf("== %s\n", path);
    const std::vector<float> mono = readStdin();
    if (mono.empty()) {
        printf("   no audio\n\n");
        return 1;
    }
    const TrackMap map = analyzeTrack(mono.data(), mono.size(), kRate, {});
    const int n = (int)map.barStarts.size();
    if (n < 2) {
        printf("   no bars found\n\n");
        return 1;
    }
    const double bar = (map.barStarts.back() - map.barStarts.front()) / (double)(n - 1);
    std::vector<double> drops;
    for (const Drop &d : map.drops) drops.push_back(map.barStart(d.bar));
    const milk::MarkMatch r = milk::matchMarks(marks, drops, bar);

    printf("   bar %.2f s (BPM %.1f)\n", bar, map.bpm);
    printf("   marks:");
    for (size_t i = 0; i < marks.size(); i++)
        printf(" %s%s", milk::formatMmSs(marks[i]).c_str(), r.markDrop[i] >= 0 ? " [hit]" : " [miss]");
    printf("\n   drops:");
    if (drops.empty()) printf(" none");
    for (size_t d = 0; d < drops.size(); d++)
        printf(" %s%s", milk::formatMmSs(drops[d]).c_str(), r.dropMarked[d] ? "" : " [extra]");
    printf("\n   hits %d, misses %d, extra drops %d\n\n", r.hits, r.misses, r.extraDrops);
    if (std::ofstream out{totalsFile, std::ios::app})
        out << marks.size() << ' ' << r.hits << ' ' << r.misses << ' ' << r.extraDrops << '\n';
    return 0;
}

} // namespace

int main(int argc, char **argv) {
    using namespace vj;
    if (argc == 3 && std::string(argv[1]) == "--marks-paths") return marksPaths(argv[2]);
    if (argc == 3 && std::string(argv[1]) == "--marks-totals") return marksTotals(argv[2]);
    if (argc == 5 && std::string(argv[1]) == "--marks") return marksForTrack(argv[2], argv[3], argv[4]);
    const char *label = argc > 1 ? argv[1] : "stdin";
    if (decimationFactor(kRate) != 1) {
        fprintf(stderr, "track_map: %g Hz does not analyse at factor 1\n", kRate);
        return 2;
    }
    const std::vector<float> mono = readStdin();
    printf("== %s\n", label);
    if (mono.empty()) {
        printf("   no audio\n\n");
        return 1;
    }

    const auto t0 = std::chrono::steady_clock::now();
    const TrackMap map = analyzeTrack(mono.data(), mono.size(), kRate, {});
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();

    const int n = (int)map.barStarts.size();
    printf("   length %s, analysed in %.0f ms\n", mmss(map.durationSeconds).c_str(), ms);
    printf("   BPM %.1f, %d bars, phrase offset %d\n", map.bpm, n, map.phraseOffset);
    printf("   steady kick: %s\n", map.steadyKick ? "yes" : "no (timer runs)");
    if (n == 0) {
        printf("\n");
        return 0;
    }
    // Bars are printed 1-based, as in the debug overlay.
    printf("   intro ends at bar %d (%s), outro starts at bar %d (%s)\n", map.introEndBar + 1,
           mmss(map.barStart(map.introEndBar)).c_str(), map.outroStartBar + 1,
           mmss(map.barStart(map.outroStartBar)).c_str());
    printf("   drops:");
    if (map.drops.empty()) printf(" none");
    for (size_t i = 0; i < map.drops.size(); i++)
        printf(" %d (%s, %+.1f dB)%s", map.drops[i].bar + 1, mmss(map.barStart(map.drops[i].bar)).c_str(),
               map.drops[i].strength, (int)i == map.biggestDrop ? " BIGGEST" : "");
    printf("\n   biggest drop: ");
    if (map.biggestDrop >= 0) printf("bar %d\n", map.drops[(size_t)map.biggestDrop].bar + 1);
    else printf("none\n");
    printf("   pauses:");
    if (map.pauses.empty()) printf(" none");
    for (const Pause &p : map.pauses) printf(" %d+%d", p.startBar + 1, p.bars);
    printf("\n   texture bars:");
    if (map.textureBars.empty()) printf(" none");
    for (int t : map.textureBars) printf(" %d", t + 1);
    printf("\n");

    // Highs density and quiet bars from the analysis' own band energies.
    analysis_detail::Frames fr;
    analysis_detail::computeFrames({mono.data(), mono.size()}, kRate, [] { return false; }, &fr);
    const double fps = kRate / (double)kHop;
    const std::vector<double> high = barLevels(map, fr.high, fps), full = barLevels(map, fr.full, fps);
    std::vector<double> kickHighs;
    for (int b = 0; b < n; b++)
        if (map.kick[b]) kickHighs.push_back(high[b]);
    const double lowerHighs = analysis_detail::percentile(kickHighs, kHighsLowerQ);
    const double upperHighs = analysis_detail::percentile(kickHighs, kHighsUpperQ);
    const double quiet = analysis_detail::percentile(full, kKickPercentile) - kQuietDb;

    std::string line(n, ' '), marks(n, ' ');
    for (int b = 0; b < n; b++) {
        if (!map.kick[b]) line[b] = full[b] < quiet ? '.' : '-';
        else line[b] = high[b] < lowerHighs ? '+' : high[b] < upperHighs ? '=' : '#';
    }
    for (int t : map.textureBars) marks[t] = 'T';
    if (map.introEndBar < n) marks[map.introEndBar] = '[';
    if (map.outroStartBar > 0 && map.outroStartBar <= n) marks[map.outroStartBar - 1] = ']';
    for (size_t i = 0; i < map.drops.size(); i++) marks[map.drops[i].bar] = (int)i == map.biggestDrop ? 'B' : 'D';

    printf("   . no kick, quiet  - no kick  + = # kick with sparse / medium / dense highs\n");
    printf("   [ intro end  ] last bar before the outro  D drop  B biggest drop  T texture change\n");
    for (int row = 0; row < n; row += kBarsPerRow) {
        const int len = std::min(kBarsPerRow, n - row);
        printf("   %4d %s\n", row + 1, line.substr(row, len).c_str());
        const std::string m = marks.substr(row, len);
        if (m.find_first_not_of(' ') != std::string::npos) printf("        %s\n", m.c_str());
    }
    printf("\n");
    return 0;
}
