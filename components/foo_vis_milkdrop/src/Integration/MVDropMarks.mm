//
//  MVDropMarks.mm
//  foo_vis_milkdrop
//

#import "MVDropMarks.h"
#include "../fb2k_sdk.h"
#include "../Core/DropMarksCore.h"

#include <cstdio>
#include <string>

namespace {

// The profile folder as a native path, or "" when it can't be resolved.
std::string profileFolder() {
    const char *url = core_api::get_profile_path();
    if (!url) return {};
    pfc::string8 native;
    try {
        if (foobar2000_io::extract_native_path(url, native)) return native.c_str();
    } catch (...) {
    }
    const std::string s = url;
    return s.rfind("file://", 0) == 0 ? s.substr(7) : s;
}

bool appendLine(const std::string &line) {
    const std::string folder = profileFolder();
    if (folder.empty()) return false;
    const std::string file = folder + "/" + milk::kMarksFileName;
    FILE *f = fopen(file.c_str(), "ab");
    if (!f) return false;
    const std::string out = line + "\n";
    const bool ok = fwrite(out.data(), 1, out.size(), f) == out.size();
    return fclose(f) == 0 && ok;
}

} // namespace

NSString *MVMarkDropNow(void) {
    static CFAbsoluteTime lastPress = 0;
    const CFAbsoluteTime now = CFAbsoluteTimeGetCurrent();
    if (lastPress != 0 && now - lastPress < milk::kMarkMinGapSeconds) return nil;
    lastPress = now;

    std::string path;
    int subsong = 0;
    double position = 0, length = 0;
    try {
        auto pc = playback_control::get();
        metadb_handle_ptr track;
        if (!pc->get_now_playing(track) || track.is_empty()) return @"No track to mark";
        length = track->get_length();
        if (!(length > 0)) return @"No track to mark";   // a stream
        path = track->get_path();
        subsong = (int)track->get_subsong_index();
        position = pc->playback_get_position();
    } catch (...) {
        return @"No track to mark";
    }
    if (!milk::markPathOk(path)) return @"Can't mark this track";
    if (!appendLine(milk::formatMarkLine(path, subsong, position))) return @"Can't mark this track";
    return [NSString stringWithUTF8String:("Drop marked at " + milk::formatMmSs(position)).c_str()];
}
