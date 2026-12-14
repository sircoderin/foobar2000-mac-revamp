//
//  MVConfig.mm
//  foo_vis_milkdrop
//

#import "MVConfig.h"
#include "../fb2k_sdk.h"
#include "../Core/TransitionCore.h"
#include "../Core/SlowPresetCore.h"
#include <string>

std::atomic<bool> g_mvShutDown{false};

NSString *const MVConfigDidChangeNotification = @"MVConfigDidChangeNotification";

namespace {

const char *const kPrefix = "foo_vis_milkdrop.";
const char *const kPresetFolder = "preset_folder";       // string, "" = default
const char *const kAutoAdvance  = "auto_advance_seconds"; // double
const char *const kShuffle      = "shuffle";              // bool as int
const char *const kSimilar      = "similar_presets";      // bool as int
const char *const kSimilarBy    = "similar_by";           // int: 0 folder, 1 settings
const char *const kChangeOnBeat = "change_on_beat";       // bool as int
const char *const kBlend        = "blend_seconds";        // double
const char *const kAdvanceRand  = "auto_advance_random_seconds"; // double
const char *const kFollow       = "follow_structure";     // bool as int
const char *const kPace         = "pace";                 // int: 0 calmer, 1 default, 2 busier
const char *const kFlashDrop    = "flash_biggest_drop";   // bool as int
const char *const kSlowPresets  = "slow_presets";         // string: relative paths, one per line
const char *const kIdleInputUid  = "idle_input_uid";      // string, "" = Nothing
const char *const kIdleInputName = "idle_input_name";     // string: last known device name

const double kDefaultAutoAdvance = milk::kAutoAdvanceDefaultSeconds;

std::string fullKey(const char *key) { return std::string(kPrefix) + key; }

fb2k::configStore::ptr store() {
    if (g_mvShutDown.load()) return nullptr;
    try { return fb2k::configStore::get(); } catch (...) { return nullptr; }
}

NSString *getString(const char *key) {
    try {
        auto s = store();
        if (s.is_valid()) {
            fb2k::stringRef v = s->getConfigString(fullKey(key).c_str(), "");
            if (v.is_valid()) return [NSString stringWithUTF8String:v->c_str()] ?: @"";
        }
    } catch (...) {}
    return @"";
}

void setString(const char *key, NSString *value) {
    try {
        auto s = store();
        if (s.is_valid()) s->setConfigString(fullKey(key).c_str(), (value ?: @"").UTF8String);
    } catch (...) {}
}

void postChange() {
    [[NSNotificationCenter defaultCenter] postNotificationName:MVConfigDidChangeNotification object:nil];
}

NSString *defaultFolder() {
    return [NSHomeDirectory() stringByAppendingPathComponent:@"Library/foobar2000-v2/milkdrop-presets"];
}

} // namespace

NSString *MVPresetFolder(void) {
    NSString *path = getString(kPresetFolder);
    if (path.length == 0) path = defaultFolder();
    return path.stringByExpandingTildeInPath;
}

NSString *MVEnsurePresetFolder(void) {
    NSString *path = MVPresetFolder();
    if ([path isEqualToString:defaultFolder()] && ![[NSFileManager defaultManager] fileExistsAtPath:path]) {
        [[NSFileManager defaultManager] createDirectoryAtPath:path withIntermediateDirectories:YES attributes:nil error:nil];
    }
    return path;
}

void MVSetPresetFolder(NSString *path) {
    NSString *value = path.length ? path.stringByStandardizingPath : @"";
    if ([value isEqualToString:defaultFolder()]) value = @"";
    if ([value isEqualToString:getString(kPresetFolder)]) return;
    setString(kPresetFolder, value);
    postChange();
}

double MVAutoAdvanceSeconds(void) {
    try {
        auto s = store();
        if (s.is_valid()) return s->getConfigFloat(fullKey(kAutoAdvance).c_str(), kDefaultAutoAdvance);
    } catch (...) {}
    return kDefaultAutoAdvance;
}

void MVSetAutoAdvanceSeconds(double seconds) {
    if (seconds == MVAutoAdvanceSeconds()) return;
    try {
        auto s = store();
        if (s.is_valid()) s->setConfigFloat(fullKey(kAutoAdvance).c_str(), seconds);
    } catch (...) {}
    postChange();
}

double MVAutoAdvanceRandomSeconds(void) {
    try {
        auto s = store();
        if (s.is_valid())
            return milk::clampAutoAdvanceRandomSeconds(
                s->getConfigFloat(fullKey(kAdvanceRand).c_str(), milk::kAutoAdvanceRandomDefaultSeconds));
    } catch (...) {}
    return milk::kAutoAdvanceRandomDefaultSeconds;
}

void MVSetAutoAdvanceRandomSeconds(double seconds) {
    seconds = milk::clampAutoAdvanceRandomSeconds(seconds);
    if (seconds == MVAutoAdvanceRandomSeconds()) return;
    try {
        auto s = store();
        if (s.is_valid()) s->setConfigFloat(fullKey(kAdvanceRand).c_str(), seconds);
    } catch (...) {}
    postChange();
}

BOOL MVShuffle(void) {
    try {
        auto s = store();
        if (s.is_valid()) return s->getConfigInt(fullKey(kShuffle).c_str(), 1) != 0;
    } catch (...) {}
    return YES;
}

void MVSetShuffle(BOOL shuffle) {
    if (shuffle == MVShuffle()) return;
    try {
        auto s = store();
        if (s.is_valid()) s->setConfigInt(fullKey(kShuffle).c_str(), shuffle ? 1 : 0);
    } catch (...) {}
    postChange();
}

BOOL MVSimilarPresets(void) {
    try {
        auto s = store();
        if (s.is_valid()) return s->getConfigInt(fullKey(kSimilar).c_str(), 1) != 0;
    } catch (...) {}
    return YES;
}

void MVSetSimilarPresets(BOOL on) {
    if (on == MVSimilarPresets()) return;
    try {
        auto s = store();
        if (s.is_valid()) s->setConfigInt(fullKey(kSimilar).c_str(), on ? 1 : 0);
    } catch (...) {}
    postChange();
}

MVSimilarByMode MVSimilarBy(void) {
    try {
        auto s = store();
        if (s.is_valid()) return s->getConfigInt(fullKey(kSimilarBy).c_str(), 0) == 1 ? MVSimilarBySettings : MVSimilarByFolder;
    } catch (...) {}
    return MVSimilarByFolder;
}

void MVSetSimilarBy(MVSimilarByMode mode) {
    if (mode != MVSimilarBySettings) mode = MVSimilarByFolder;
    if (mode == MVSimilarBy()) return;
    try {
        auto s = store();
        if (s.is_valid()) s->setConfigInt(fullKey(kSimilarBy).c_str(), (int64_t)mode);
    } catch (...) {}
    postChange();
}

BOOL MVChangeOnBeat(void) {
    try {
        auto s = store();
        if (s.is_valid()) return s->getConfigInt(fullKey(kChangeOnBeat).c_str(), 1) != 0;
    } catch (...) {}
    return YES;
}

void MVSetChangeOnBeat(BOOL on) {
    if (on == MVChangeOnBeat()) return;
    try {
        auto s = store();
        if (s.is_valid()) s->setConfigInt(fullKey(kChangeOnBeat).c_str(), on ? 1 : 0);
    } catch (...) {}
    postChange();
}

double MVBlendSeconds(void) {
    try {
        auto s = store();
        if (s.is_valid())
            return milk::clampBlendSeconds(s->getConfigFloat(fullKey(kBlend).c_str(), milk::kBlendDefaultSeconds));
    } catch (...) {}
    return milk::kBlendDefaultSeconds;
}

void MVSetBlendSeconds(double seconds) {
    seconds = milk::clampBlendSeconds(seconds);
    if (seconds == MVBlendSeconds()) return;
    try {
        auto s = store();
        if (s.is_valid()) s->setConfigFloat(fullKey(kBlend).c_str(), seconds);
    } catch (...) {}
    postChange();
}

BOOL MVFollowStructure(void) {
    try {
        auto s = store();
        if (s.is_valid()) return s->getConfigInt(fullKey(kFollow).c_str(), 1) != 0;
    } catch (...) {}
    return YES;
}

void MVSetFollowStructure(BOOL on) {
    if (on == MVFollowStructure()) return;
    try {
        auto s = store();
        if (s.is_valid()) s->setConfigInt(fullKey(kFollow).c_str(), on ? 1 : 0);
    } catch (...) {}
    postChange();
}

NSInteger MVPace(void) {
    try {
        auto s = store();
        if (s.is_valid()) {
            int64_t v = s->getConfigInt(fullKey(kPace).c_str(), 1);
            return (v >= 0 && v <= 2) ? (NSInteger)v : 1;
        }
    } catch (...) {}
    return 1;
}

void MVSetPace(NSInteger pace) {
    pace = MIN(MAX(pace, (NSInteger)0), (NSInteger)2);
    if (pace == MVPace()) return;
    try {
        auto s = store();
        if (s.is_valid()) s->setConfigInt(fullKey(kPace).c_str(), (int64_t)pace);
    } catch (...) {}
    postChange();
}

BOOL MVFlashBiggestDrop(void) {
    try {
        auto s = store();
        if (s.is_valid()) return s->getConfigInt(fullKey(kFlashDrop).c_str(), 1) != 0;
    } catch (...) {}
    return YES;
}

void MVSetFlashBiggestDrop(BOOL on) {
    if (on == MVFlashBiggestDrop()) return;
    try {
        auto s = store();
        if (s.is_valid()) s->setConfigInt(fullKey(kFlashDrop).c_str(), on ? 1 : 0);
    } catch (...) {}
    postChange();
}

NSArray<NSString *> *MVSlowPresets(void) {
    NSMutableArray<NSString *> *out = [NSMutableArray array];
    for (const std::string &rel : milk::parseSlowList(getString(kSlowPresets).UTF8String ?: "")) {
        NSString *s = [NSString stringWithUTF8String:rel.c_str()];
        if (s) [out addObject:s];
    }
    return out;
}

BOOL MVAddSlowPreset(NSString *relPath) {
    const std::string stored = getString(kSlowPresets).UTF8String ?: "";
    const std::string updated = milk::addToSlowList(stored, relPath.UTF8String ?: "");
    if (updated == stored) return NO;
    setString(kSlowPresets, [NSString stringWithUTF8String:updated.c_str()] ?: @"");
    postChange();
    return YES;
}

void MVForgetSlowPresets(void) {
    if (getString(kSlowPresets).length == 0) return;
    setString(kSlowPresets, @"");
    postChange();
}

NSString *MVShownFilePath(void) {
    return [NSHomeDirectory() stringByAppendingPathComponent:@"Library/foobar2000-v2/milkdrop-shown.bin"];
}

NSString *MVIdleInputUID(void) { return getString(kIdleInputUid); }

NSString *MVIdleInputName(void) { return getString(kIdleInputName); }

void MVSetIdleInput(NSString *uid, NSString *name) {
    uid = uid ?: @"";
    name = name ?: @"";
    if (uid.length > 0 && name.length == 0) name = uid;   // a stored name is never empty
    const BOOL uidChanged = ![uid isEqualToString:getString(kIdleInputUid)];
    if (name.length > 0 && ![name isEqualToString:getString(kIdleInputName)]) setString(kIdleInputName, name);
    if (!uidChanged) return;
    setString(kIdleInputUid, uid);
    postChange();
}
