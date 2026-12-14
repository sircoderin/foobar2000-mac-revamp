//
//  MVVisualizerView.mm
//  foo_vis_milkdrop
//
//  Rendering surface: a layer-hosting child view whose layer is an MVGLLayer
//  (CAOpenGLLayer, synchronous). Core Animation creates the CGL context, makes it
//  current, binds its own target framebuffer (not 0) and calls -drawInCGLContext:
//  on the main thread; projectM is patched to draw into that framebuffer
//  (patches/projectm-4.1.8-target-framebuffer.patch).
//
//  Threading:
//  - Main thread: AppKit, foobar2000 services, config, preset scanning results,
//    preset loads (under the CGL lock with the context current), render-gate inputs,
//    and the layer's draw callbacks.
//  - CVDisplayLink thread: a clock only. It evaluates the render gate from the snapshot
//    + feed atomics and posts one coalesced main-thread display request. No GL work.
//

#import "MVVisualizerView.h"
#import "MVFadeOverlay.h"
#import "../Integration/MVAudioFeed.h"
#import "../Integration/MVConfig.h"
#import "../Integration/MVDropMarks.h"
#import "../Integration/MVInputCapture.h"
#import "../Integration/MVInputDevices.h"
#import "../Integration/MVTrackAnalyzer.h"
#import "../Integration/MVStructureFollower.h"
#import <QuartzCore/QuartzCore.h>
#import <OpenGL/OpenGL.h>
#import <OpenGL/gl3.h>
#include "../fb2k_sdk.h"
#include "../Core/PresetCycleCore.h"
#include "../Core/PresetFeaturesCore.h"
#include "../Core/ShownStoreCore.h"
#include "../Core/SlowPresetCore.h"
#include "../Core/TextureCheckCore.h"
#include "../Core/InputSourceCore.h"
#include "../Core/RenderGateCore.h"
#include "../Core/StructureFollowerCore.h"
#include "../Core/TransitionCore.h"
#include "../Core/VJDirectorCore.h"

#include <projectM-4/audio.h>
#include <projectM-4/callbacks.h>
#include <projectM-4/core.h>
#include <projectM-4/parameters.h>
#include <projectM-4/render_opengl.h>

#include <mach/mach_time.h>
#include <memory>
#include <mutex>

#pragma clang diagnostic ignored "-Wdeprecated-declarations"   // CGL / CAOpenGLLayer are deprecated but required here

namespace {

const double kPresetDurationSeconds = 1.0e6;   // auto-advance is driven by PresetCycle, not projectM
const double kNameShowSeconds = 2.0;
const double kNameFadeSeconds = 0.3;
const double kHousekeepingInterval = 0.5;
const size_t kSilenceFrames = 735;             // 1/60 s at 44.1 kHz
const double kFrameIntervalSeconds = 1.0 / 60.0; // display requests capped at ~60 Hz on faster displays
const double kFrameToleranceSeconds = 0.002;     // tick jitter allowance, so 60 Hz never halves

NSHashTable<MVVisualizerView *> *g_liveViews = nil;   // weak; for on_quit

// Posted (main thread, no object) when MVInputCapture's open or sounding state changes; every view
// re-reads the state. The capture's one onStateChange block is installed (and never cleared by a view)
// the first time any view asks for a device, so the Nothing setting never creates the capture.
NSString *const kMVInputCaptureStateNotification = @"MVInputCaptureStateNotification";
bool g_inputCaptureHandlerInstalled = false;   // main thread

void MVInstallInputCaptureHandler() {
    if (g_inputCaptureHandlerInstalled) return;
    g_inputCaptureHandlerInstalled = true;
    [MVInputCapture shared].onStateChange = ^{
        [[NSNotificationCenter defaultCenter] postNotificationName:kMVInputCaptureStateNotification object:nil];
    };
}

bool g_presetLocked = false;   // main thread; shared, so the lock follows the active renderer
// Main thread. The preset showing now (full path, "" before the first load), recorded by
// every load so a view taking over continues from it. This run only: a launch starts
// with a preset not shown before (PresetCycle::startPick).
NSString *g_sharedPreset = @"";

// Presets shown in the current run, shared by every view and persisted in
// MVShownFilePath() (main thread). Views export to it after each load and import
// from it when they take over rendering.
struct ShownState {
    bool loaded = false;
    uint64_t folderHash = 0;
    std::vector<uint64_t> hashes;
    bool dirty = false;
    double lastSave = 0;
};
ShownState g_shown;
const double kShownSaveInterval = 30.0;

// Everything the background scan hands to the main thread.
struct ScanResult {
    std::shared_ptr<std::vector<std::string>> paths;   // sorted
    std::vector<uint64_t> hashes;                      // stable hash per path
    uint64_t folderHash = 0;
    std::vector<uint64_t> stored;                      // shown hashes from the file
    std::vector<bool> missingTextures;                 // per path: samples an image that isn't installed
    std::vector<float> features;                       // normalised table, only when requested
    std::string resolvedFolder;                        // the folder with symlinks resolved (as the paths are)
};

// Reads a preset whole (capped) into buf; false when unreadable.
bool MVReadPreset(const std::string &path, std::string &buf, size_t cap) {
    FILE *f = fopen(path.c_str(), "rb");
    if (!f) return false;
    buf.resize(cap);
    size_t n = fread(&buf[0], 1, cap, f);
    fclose(f);
    buf.resize(n);
    return true;
}

// Writes atomically (temp file + rename). Plain file I/O: safe after on_quit.
void MVSaveShown(bool force) {
    if (!g_shown.loaded || !g_shown.dirty) return;
    double now = CACurrentMediaTime();
    if (!force && now - g_shown.lastSave < kShownSaveInterval) return;
    std::string bytes = milk::serializeShown(g_shown.folderHash, g_shown.hashes);
    NSData *data = [NSData dataWithBytes:bytes.data() length:bytes.size()];
    [data writeToFile:MVShownFilePath() atomically:YES];
    g_shown.dirty = false;
    g_shown.lastSave = now;
}

// Render-gate inputs owned by the view (playback state comes from the feed's atomics).
// inputOpenForView: this view asked for the input device and it is open (main thread keeps it,
// so other threads never read MVInputCapture.open).
struct ViewInputs {
    bool hasWindow = false, viewHidden = false, windowMiniaturized = false, windowOccluded = false,
         isActiveRenderer = false, inputOpenForView = false;
};

// Display link user data. The callback holds `lock` for the whole frame; teardown
// clears `view` under the same lock, so no frame runs after teardown.
struct LinkContext {
    std::mutex lock;
    __unsafe_unretained MVVisualizerView *view = nil;
};

// Locks ctx, makes it current, and restores the previous current context on exit.
struct ScopedCGL {
    CGLContextObj ctx, prev;
    explicit ScopedCGL(CGLContextObj c) : ctx(c), prev(CGLGetCurrentContext()) {
        CGLLockContext(ctx);
        CGLSetCurrentContext(ctx);
    }
    ~ScopedCGL() {
        CGLSetCurrentContext(prev);
        CGLUnlockContext(ctx);
    }
    ScopedCGL(const ScopedCGL &) = delete;
    ScopedCGL &operator=(const ScopedCGL &) = delete;
};

NSAttributedString *shadowedString(NSString *text, NSFont *font, NSTextAlignment alignment) {
    NSShadow *shadow = [[NSShadow alloc] init];
    shadow.shadowColor = [NSColor colorWithWhite:0 alpha:0.8];
    shadow.shadowBlurRadius = 3;
    shadow.shadowOffset = NSMakeSize(0, -1);
    NSMutableParagraphStyle *para = [[NSMutableParagraphStyle alloc] init];
    para.alignment = alignment;
    return [[NSAttributedString alloc] initWithString:text ?: @"" attributes:@{
        NSFontAttributeName: font,
        NSForegroundColorAttributeName: [NSColor whiteColor],
        NSShadowAttributeName: shadow,
        NSParagraphStyleAttributeName: para,
    }];
}

} // namespace

@interface MVVisualizerView () <NSMenuDelegate>
- (void)mv_tickFromDisplayLink:(uint64_t)hostTime;
- (void)mv_shutdown;
- (void)mv_presetFailed:(const char *)file message:(const char *)message;
- (void)mv_presetSwitchRequested:(bool)isHardCut;
// MVGLLayer callbacks (main thread)
- (void)mv_layerCreatedContext:(CGLContextObj)ctx;
- (void)mv_layerReleasingContext:(CGLContextObj)ctx;
- (BOOL)mv_layerCanDraw;
- (void)mv_layerDrawInContext:(CGLContextObj)ctx;
@end

#pragma mark - MVGLLayer

@interface MVGLLayer : CAOpenGLLayer
@property (nonatomic, weak) MVVisualizerView *owner;
@end

@implementation MVGLLayer

- (CGLPixelFormatObj)copyCGLPixelFormatForDisplayMask:(uint32_t)mask {
    CGLPixelFormatAttribute attrs[] = {
        kCGLPFAOpenGLProfile, (CGLPixelFormatAttribute)kCGLOGLPVersion_3_2_Core,
        kCGLPFAAccelerated,
        kCGLPFADisplayMask, (CGLPixelFormatAttribute)mask,
        kCGLPFAColorSize, (CGLPixelFormatAttribute)24,
        kCGLPFAAlphaSize, (CGLPixelFormatAttribute)8,
        kCGLPFADepthSize, (CGLPixelFormatAttribute)24,
        (CGLPixelFormatAttribute)0
    };
    CGLPixelFormatObj pf = NULL;
    GLint count = 0;
    if (CGLChoosePixelFormat(attrs, &pf, &count) != kCGLNoError || !pf) {
        attrs[3] = (CGLPixelFormatAttribute)0;   // drop the display mask and everything after
        pf = NULL;
        CGLChoosePixelFormat(attrs, &pf, &count);
    }
    return pf;
}

- (CGLContextObj)copyCGLContextForPixelFormat:(CGLPixelFormatObj)pf {
    CGLContextObj ctx = [super copyCGLContextForPixelFormat:pf];
    if (ctx) [self.owner mv_layerCreatedContext:ctx];
    return ctx;
}

- (void)releaseCGLContext:(CGLContextObj)ctx {
    [self.owner mv_layerReleasingContext:ctx];
    [super releaseCGLContext:ctx];
}

- (BOOL)canDrawInCGLContext:(CGLContextObj)ctx
                pixelFormat:(CGLPixelFormatObj)pf
               forLayerTime:(CFTimeInterval)t
                displayTime:(const CVTimeStamp *)ts {
    MVVisualizerView *owner = self.owner;
    return owner ? [owner mv_layerCanDraw] : NO;
}

- (void)drawInCGLContext:(CGLContextObj)ctx
             pixelFormat:(CGLPixelFormatObj)pf
            forLayerTime:(CFTimeInterval)t
             displayTime:(const CVTimeStamp *)ts {
    [self.owner mv_layerDrawInContext:ctx];
    [super drawInCGLContext:ctx pixelFormat:pf forLayerTime:t displayTime:ts];   // flushes
}

@end

// Layer-hosting view for the GL layer; never takes mouse events (they go to the visualizer view).
@interface MVGLHostView : NSView
@end

@implementation MVGLHostView
- (NSView *)hitTest:(NSPoint)point { return nil; }
- (BOOL)isOpaque { return YES; }
@end

static CVReturn MVDisplayLinkCallback(CVDisplayLinkRef, const CVTimeStamp *, const CVTimeStamp *outputTime,
                                      CVOptionFlags, CVOptionFlags *, void *userData) {
    LinkContext *ctx = static_cast<LinkContext *>(userData);
    std::lock_guard<std::mutex> g(ctx->lock);
    if (!ctx->view || g_mvShutDown.load()) return kCVReturnSuccess;
    @autoreleasepool {
        [ctx->view mv_tickFromDisplayLink:(outputTime ? outputTime->hostTime : mach_absolute_time())];
    }
    return kCVReturnSuccess;
}

static void MVPresetSwitchFailed(const char *file, const char *message, void *userData) {
    [(__bridge MVVisualizerView *)userData mv_presetFailed:file message:message];
}

static void MVPresetSwitchRequested(bool isHardCut, void *userData) {
    [(__bridge MVVisualizerView *)userData mv_presetSwitchRequested:isHardCut];
}

@implementation MVVisualizerView {
    // GL surface
    MVGLHostView *_glHost;
    MVGLLayer *_glLayer;

    // GL / projectM (guarded by the CGL lock). _cgl is the layer's context (retained).
    CGLContextObj _cgl;
    projectm_handle _pm;
    size_t _pmWidth, _pmHeight;
    std::vector<float> _audio;     // render scratch
    std::vector<float> _silence;

    // One-shot layer draws while the clock is stopped (main thread)
    BOOL _offClearPending;
    BOOL _frozenFramePending;
    int _lastState;                // milk::RenderState of the last mv_updateRenderState, -1 = none

    // Display link (main thread)
    CVDisplayLinkRef _link;
    LinkContext *_linkCtx;
    BOOL _linkRunning;
    BOOL _frozenShown;
    std::atomic<bool> _stateCheckPending;
    std::atomic<bool> _displayPending;  // a display request from the link is queued on main
    uint64_t _nextDueHostTime;          // link thread only (serialised by LinkContext::lock)
    uint64_t _frameHostTicks;           // set once in init
    uint64_t _toleranceHostTicks;       // set once in init

    std::mutex _inputsLock;
    ViewInputs _inputs;            // guarded by _inputsLock

    MVAudioFeed *_feed;            // set once in init

    // Idle input device (main thread; layer draws included)
    NSString *_wantedInputUID;     // non-nil: this view asked MVInputCapture for this device (its wish)
    BOOL _sourceIsInput;           // the input device drives the view (last evaluation of the gate)
    double _lastLoadMs;            // the last preset load time handed to the follower (-1 before any)
    NSArray<id> *_inputObservers;

    // Presets (main thread)
    std::unique_ptr<milk::PresetCycle> _cycle;
    NSString *_scannedFolder;
    NSUInteger _scanGeneration;
    std::shared_ptr<std::vector<std::string>> _scanPaths;   // the list behind _cycle
    std::shared_ptr<std::vector<uint64_t>> _pathHashes;    // stable hash per _cycle index
    uint64_t _folderHash;
    uint64_t _exportedShownVersion;
    BOOL _featuresPending;      // a feature extraction for _scanGeneration is running
    BOOL _shuffle;
    NSString *_currentPresetPath;
    double _secondsOnPreset;
    double _presetRandomUnit;   // per-preset draw in [0, 1] for the random auto-advance extra
    BOOL _userBlend;            // the load in progress was triggered by a key
    BOOL _needsInitialLoad;
    BOOL _loadingSync;             // inside projectm_load_preset_file on the main thread
    double _blendOverride;         // > 0: blend seconds for the load in progress (structure follower)
    BOOL _punchOverride;           // the load in progress is a drop: the punch transition (structure follower)
    BOOL _hasPunch;                // projectM compiled the punch shader; without it drops are hard cuts
    double _lastFollowTime;        // CACurrentMediaTime of the previous mv_followStructure (0: none yet)
    vj::LoadTimeAverage _loadTimes; // recent preset load times: the hard-cut lead
    BOOL _following;               // the follower's state as last seen by this view's frame
    std::vector<bool> _missingTextures; // per _cycle index, from the scan (OR-ed with the slow list)
    std::vector<std::string> _cycleFolders; // folder behind _cycle: symlink-resolved, then as configured

    // Slow presets (main thread, layer draws included)
    milk::DrawTimer _drawTimer;    // the current preset's draw times; reset on each load
    BOOL _slowHandled;             // the current preset's Slow verdict was acted on
    BOOL _resizedThisFrame;        // projectM's window size changed for the coming frame
    double _transitionUntil;       // CACurrentMediaTime when the last load's blend/punch ends
    MVFadeOverlay _fade;           // dim and flash; lives with _pm (same context)
    BOOL _syncFailed;
    NSString *_syncFailMessage;

    // Overlay (main thread)
    NSTextField *_nameLabel;
    NSUInteger _nameToken;
    NSView *_dimView;
    NSStackView *_messageStack;
    NSTextField *_messageLabel;
    NSButton *_messageButton;
    void (^_messageAction)(void);
    NSString *_externalMessage;
    NSString *_externalButtonTitle;
    NSString *_presetMessage;
    NSButton *_openButton;
    NSPopUpButton *_listenButton;                    // pull-down: what to listen to while foobar2000 is idle
    NSLayoutConstraint *_listenBesideOpen;           // trailing to Open in Window's leading
    NSLayoutConstraint *_listenAtEdge;               // trailing to the view (no Open in Window)
    NSTrackingArea *_hoverArea;
    BOOL _hovering;
    NSView *_debugBox;              // D key: the follower's status, bottom left
    NSTextField *_debugLabel;
    NSLayoutConstraint *_nameBottom;        // name label above the debug box while it shows
    NSLayoutConstraint *_nameAboveDebug;

    NSTimer *_housekeeping;
    NSMutableArray<id> *_windowObservers;
    id _configObserver;
    BOOL _shutDown;
}

- (instancetype)initWithFrame:(NSRect)frameRect {
    if ((self = [super initWithFrame:frameRect])) {
        self.wantsLayer = YES;
        _silence.assign(kSilenceFrames * 2, 0.0f);
        _stateCheckPending.store(false);
        _displayPending.store(false);
        _nextDueHostTime = 0;
        _frameHostTicks = (uint64_t)(kFrameIntervalSeconds * CVGetHostClockFrequency());
        _toleranceHostTicks = (uint64_t)(kFrameToleranceSeconds * CVGetHostClockFrequency());
        _lastState = -1;
        _lastLoadMs = -1;
        _windowObservers = [NSMutableArray array];
        _feed = [[MVAudioFeed alloc] init];
        __weak MVVisualizerView *weakSelf = self;
        _feed.onPlaybackStateChange = ^{ [weakSelf mv_updateRenderState]; };

        [self mv_buildGLSurface];
        [self mv_buildOverlay];

        _configObserver = [[NSNotificationCenter defaultCenter]
            addObserverForName:MVConfigDidChangeNotification object:nil queue:[NSOperationQueue mainQueue]
                    usingBlock:^(NSNotification *) { [weakSelf mv_configChanged]; }];
        NSNotificationCenter *nc = [NSNotificationCenter defaultCenter];
        _inputObservers = @[
            [nc addObserverForName:kMVInputCaptureStateNotification object:nil queue:[NSOperationQueue mainQueue]
                        usingBlock:^(NSNotification *) { [weakSelf mv_updateRenderState]; }],
            [nc addObserverForName:MVInputDevicesDidChangeNotification object:nil queue:[NSOperationQueue mainQueue]
                        usingBlock:^(NSNotification *) {
                            [weakSelf mv_updateRenderState];
                            [weakSelf mv_refreshListenTitleIfShown];
                        }],
        ];

        if (!g_liveViews) g_liveViews = [NSHashTable weakObjectsHashTable];
        [g_liveViews addObject:self];

        [self reloadPresets];
    }
    return self;
}

- (void)dealloc {
    [self mv_teardown];
    if (_link) { CVDisplayLinkRelease(_link); _link = NULL; }
    delete _linkCtx;
    _linkCtx = nullptr;
    if (_cgl) { CGLReleaseContext(_cgl); _cgl = NULL; }
}

- (BOOL)isOpaque { return YES; }

// Stops rendering and destroys projectM. No foobar2000 calls (safe from dealloc).
- (void)mv_teardown {
    [_housekeeping invalidate];
    _housekeeping = nil;
    for (id o in _windowObservers) [[NSNotificationCenter defaultCenter] removeObserver:o];
    [_windowObservers removeAllObjects];
    if (_configObserver) { [[NSNotificationCenter defaultCenter] removeObserver:_configObserver]; _configObserver = nil; }
    for (id o in _inputObservers) [[NSNotificationCenter defaultCenter] removeObserver:o];
    _inputObservers = nil;
    [self mv_withdrawInputWish];

    if (_linkCtx) {
        std::lock_guard<std::mutex> g(_linkCtx->lock);   // waits for an in-flight frame
        _linkCtx->view = nil;
    }
    if (_link) CVDisplayLinkStop(_link);
    _linkRunning = NO;

    _glLayer.owner = nil;   // no more draws or context callbacks
    [self mv_destroyProjectM];
}

// Main thread. Destroys projectM in its context (outside a layer draw).
- (void)mv_destroyProjectM {
    if (!_cgl || !_pm) return;
    ScopedCGL lock(_cgl);
    projectm_set_preset_switch_failed_event_callback(_pm, NULL, NULL);
    projectm_set_preset_switch_requested_event_callback(_pm, NULL, NULL);
    _fade.destroy();
    projectm_destroy(_pm);
    _pm = NULL;
    _hasPunch = NO;
    _pmWidth = _pmHeight = 0;
}

- (void)mv_shutdown {
    if (_shutDown) return;
    _shutDown = YES;
    [self mv_teardown];
    [_feed shutdown];
    _cycle.reset();
}

#pragma mark - GL surface

- (void)mv_buildGLSurface {
    _glLayer = [MVGLLayer layer];
    _glLayer.owner = self;
    _glLayer.asynchronous = NO;
    _glLayer.needsDisplayOnBoundsChange = YES;
    _glLayer.opaque = YES;
    _glLayer.backgroundColor = [NSColor blackColor].CGColor;
    _glLayer.contentsScale = NSScreen.mainScreen.backingScaleFactor ?: 1.0;

    _glHost = [[MVGLHostView alloc] initWithFrame:self.bounds];
    _glHost.autoresizingMask = NSViewWidthSizable | NSViewHeightSizable;
    _glHost.layer = _glLayer;     // layer first, then wantsLayer: a layer-hosting view
    _glHost.wantsLayer = YES;
    [self addSubview:_glHost];
}

- (void)mv_requestLayerDisplay {
    [_glLayer setNeedsDisplay];
}

- (void)mv_updateContentsScale {
    CGFloat scale = self.window.backingScaleFactor;
    if (scale <= 0) scale = NSScreen.mainScreen.backingScaleFactor ?: 1.0;
    if (_glLayer.contentsScale != scale) _glLayer.contentsScale = scale;
}

// Backing scale changes (Retina <-> non-Retina display) resize the drawable without a bounds change.
- (void)viewDidChangeBackingProperties {
    [super viewDidChangeBackingProperties];
    [self mv_updateContentsScale];
    [self mv_requestLayerDisplay];
}

#pragma mark - Overlay

- (void)mv_buildOverlay {
    _dimView = [[NSView alloc] initWithFrame:self.bounds];
    _dimView.wantsLayer = YES;
    _dimView.layer.backgroundColor = [NSColor blackColor].CGColor;
    _dimView.alphaValue = 0.2;
    _dimView.hidden = YES;
    _dimView.autoresizingMask = NSViewWidthSizable | NSViewHeightSizable;
    [self addSubview:_dimView];

    _nameLabel = [NSTextField labelWithString:@""];
    _nameLabel.wantsLayer = YES;
    _nameLabel.alphaValue = 0;
    _nameLabel.lineBreakMode = NSLineBreakByTruncatingTail;
    _nameLabel.translatesAutoresizingMaskIntoConstraints = NO;
    [self addSubview:_nameLabel];

    _messageLabel = [NSTextField wrappingLabelWithString:@""];
    _messageLabel.selectable = NO;
    _messageLabel.translatesAutoresizingMaskIntoConstraints = NO;
    [_messageLabel setContentCompressionResistancePriority:NSLayoutPriorityDefaultLow
                                            forOrientation:NSLayoutConstraintOrientationHorizontal];
    _messageButton = [NSButton buttonWithTitle:@"" target:self action:@selector(mv_messageButtonClicked:)];
    _messageButton.bezelStyle = NSBezelStyleRounded;
    _messageStack = [NSStackView stackViewWithViews:@[_messageLabel, _messageButton]];
    _messageStack.orientation = NSUserInterfaceLayoutOrientationVertical;
    _messageStack.alignment = NSLayoutAttributeCenterX;
    _messageStack.spacing = 10;
    _messageStack.hidden = YES;
    _messageStack.translatesAutoresizingMaskIntoConstraints = NO;
    [self addSubview:_messageStack];

    _openButton = [NSButton buttonWithTitle:@"Open in Window" target:self action:@selector(mv_openInWindowClicked:)];
    _openButton.bezelStyle = NSBezelStyleRounded;
    _openButton.controlSize = NSControlSizeSmall;
    _openButton.font = [NSFont systemFontOfSize:[NSFont systemFontSizeForControlSize:NSControlSizeSmall]];
    _openButton.hidden = YES;
    _openButton.translatesAutoresizingMaskIntoConstraints = NO;
    [self addSubview:_openButton];

    _listenButton = [[NSPopUpButton alloc] initWithFrame:NSZeroRect pullsDown:YES];
    _listenButton.bezelStyle = NSBezelStyleRounded;
    _listenButton.controlSize = NSControlSizeSmall;
    _listenButton.font = [NSFont systemFontOfSize:[NSFont systemFontSizeForControlSize:NSControlSizeSmall]];
    _listenButton.autoenablesItems = NO;
    _listenButton.menu.autoenablesItems = NO;
    _listenButton.menu.delegate = self;
    _listenButton.hidden = YES;
    _listenButton.translatesAutoresizingMaskIntoConstraints = NO;
    [_listenButton addItemWithTitle:@"Listen: Nothing"];
    [self addSubview:_listenButton];
    _listenBesideOpen = [_listenButton.trailingAnchor constraintEqualToAnchor:_openButton.leadingAnchor constant:-8];
    _listenAtEdge = [_listenButton.trailingAnchor constraintEqualToAnchor:self.trailingAnchor constant:-8];

    _debugBox = [[NSView alloc] initWithFrame:NSZeroRect];
    _debugBox.wantsLayer = YES;
    _debugBox.layer.backgroundColor = [NSColor colorWithWhite:0 alpha:0.5].CGColor;
    _debugBox.layer.cornerRadius = 4;
    _debugBox.hidden = YES;
    _debugBox.translatesAutoresizingMaskIntoConstraints = NO;
    _debugLabel = [NSTextField labelWithString:@""];   // one line per "\n", sized to the text
    _debugLabel.maximumNumberOfLines = 0;
    _debugLabel.font = [NSFont monospacedSystemFontOfSize:11 weight:NSFontWeightRegular];
    _debugLabel.textColor = [NSColor whiteColor];
    _debugLabel.translatesAutoresizingMaskIntoConstraints = NO;
    [_debugBox addSubview:_debugLabel];
    [self addSubview:_debugBox];

    _nameBottom = [_nameLabel.bottomAnchor constraintEqualToAnchor:self.bottomAnchor constant:-10];
    _nameAboveDebug = [_nameLabel.bottomAnchor constraintEqualToAnchor:_debugBox.topAnchor constant:-6];

    [NSLayoutConstraint activateConstraints:@[
        [_nameLabel.leadingAnchor constraintEqualToAnchor:self.leadingAnchor constant:12],
        _nameBottom,
        [_nameLabel.trailingAnchor constraintLessThanOrEqualToAnchor:self.trailingAnchor constant:-12],

        [_messageStack.centerXAnchor constraintEqualToAnchor:self.centerXAnchor],
        [_messageStack.centerYAnchor constraintEqualToAnchor:self.centerYAnchor],
        [_messageStack.leadingAnchor constraintGreaterThanOrEqualToAnchor:self.leadingAnchor constant:20],
        [_messageStack.trailingAnchor constraintLessThanOrEqualToAnchor:self.trailingAnchor constant:-20],
        [_messageLabel.widthAnchor constraintLessThanOrEqualToConstant:420],

        [_openButton.bottomAnchor constraintEqualToAnchor:self.bottomAnchor constant:-8],
        [_openButton.trailingAnchor constraintEqualToAnchor:self.trailingAnchor constant:-8],
        [_listenButton.bottomAnchor constraintEqualToAnchor:self.bottomAnchor constant:-8],
        _listenAtEdge,

        [_debugBox.leadingAnchor constraintEqualToAnchor:self.leadingAnchor constant:12],
        [_debugBox.bottomAnchor constraintEqualToAnchor:self.bottomAnchor constant:-10],
        [_debugBox.trailingAnchor constraintLessThanOrEqualToAnchor:self.trailingAnchor constant:-12],
        [_debugLabel.leadingAnchor constraintEqualToAnchor:_debugBox.leadingAnchor constant:6],
        [_debugLabel.trailingAnchor constraintEqualToAnchor:_debugBox.trailingAnchor constant:-6],
        [_debugLabel.topAnchor constraintEqualToAnchor:_debugBox.topAnchor constant:4],
        [_debugLabel.bottomAnchor constraintEqualToAnchor:_debugBox.bottomAnchor constant:-4],
    ]];
}

// D key: shows or hides the follower's status (refreshed by mv_housekeeping, twice a second).
- (void)mv_toggleDebug {
    BOOL show = _debugBox.hidden;
    _debugBox.hidden = !show;
    _nameBottom.active = !show;
    _nameAboveDebug.active = show;
    if (show) [self mv_refreshDebug];
}

- (void)mv_refreshDebug {
    if (_debugBox.hidden) return;
    NSString *status = nil;
    if (_sourceIsInput) {
        const std::string t = vj::inputStatusText(MVIdleInputName().UTF8String ?: "", _lastLoadMs);
        status = [NSString stringWithUTF8String:t.c_str()] ?: @"";
    } else {
        status = [[MVStructureFollower shared] debugText];
    }
    NSString *text = [status stringByAppendingFormat:@"\n%s", milk::drawLine(_drawTimer.averageMs()).c_str()];
    if (![_debugLabel.stringValue isEqualToString:text]) _debugLabel.stringValue = text;
}

- (void)showOverlayMessage:(NSString *)message buttonTitle:(NSString *)title action:(void (^)(void))action {
    _externalMessage = [message copy];
    _externalButtonTitle = [title copy];
    _messageAction = [action copy];
    [self mv_refreshMessage];
}

- (void)mv_refreshMessage {
    NSString *text = _externalMessage ?: _presetMessage;
    if (text.length == 0) {
        _messageStack.hidden = YES;
        return;
    }
    _messageLabel.attributedStringValue =
        shadowedString(text, [NSFont systemFontOfSize:13 weight:NSFontWeightMedium], NSTextAlignmentCenter);
    BOOL showButton = _externalMessage && _externalButtonTitle.length > 0;
    _messageButton.title = showButton ? _externalButtonTitle : @"";
    _messageButton.hidden = !showButton;
    _messageStack.hidden = NO;
}

- (void)mv_messageButtonClicked:(id)sender {
    if (_externalMessage && _messageAction) _messageAction();
}

- (void)setOnOpenInWindow:(void (^)(void))onOpenInWindow {
    _onOpenInWindow = [onOpenInWindow copy];
    [self mv_updateOpenButton];
}

// "Open in Window" (bottom right) shows only while the pointer is over the view.
- (void)mv_updateOpenButton {
    BOOL showOpen = _onOpenInWindow && _hovering;
    _openButton.hidden = !showOpen;
    // The listen button sits left of Open in Window, or takes its place when that is absent.
    _listenBesideOpen.active = NO;
    _listenAtEdge.active = NO;
    (showOpen ? _listenBesideOpen : _listenAtEdge).active = YES;
    if (_hovering && _listenButton.hidden) [self mv_refreshListenTitle];
    _listenButton.hidden = !_hovering;
}

- (void)mv_refreshListenTitleIfShown {
    if (!_listenButton.hidden) [self mv_refreshListenTitle];
}

// Title of the listen button. With the setting at Nothing no device list is read (same as 1.1.1).
- (void)mv_refreshListenTitle {
    NSString *uid = MVIdleInputUID() ?: @"";
    NSString *name = MVIdleInputName() ?: @"";
    std::vector<milk::InputDevice> devices;
    milk::MicAccess access = milk::MicAccess::Unknown;
    if (uid.length > 0) {
        devices = [MVInputDevices.shared devices];
        access = [MVInputDevices.shared access];
    }
    const std::string t = milk::listenButtonTitle(devices, uid.UTF8String ?: "", name.UTF8String ?: "", access);
    NSString *title = [NSString stringWithUTF8String:t.c_str()] ?: @"";
    if (_listenButton.numberOfItems == 0) [_listenButton addItemWithTitle:title];
    else [_listenButton itemAtIndex:0].title = title;
}

// Rebuilt each time the menu opens: access can change in System Settings without a notice.
- (void)menuNeedsUpdate:(NSMenu *)menu {
    if (menu != _listenButton.menu) return;
    NSString *uid = MVIdleInputUID() ?: @"";
    NSString *name = MVIdleInputName() ?: @"";
    const std::vector<milk::InputDevice> devices = [MVInputDevices.shared devices];
    const milk::MicAccess access = [MVInputDevices.shared access];
    const std::string t = milk::listenButtonTitle(devices, uid.UTF8String ?: "", name.UTF8String ?: "", access);
    [menu removeAllItems];
    menu.autoenablesItems = NO;
    NSMenuItem *titleItem = [[NSMenuItem alloc] initWithTitle:[NSString stringWithUTF8String:t.c_str()] ?: @""
                                                       action:nil keyEquivalent:@""];
    [menu addItem:titleItem];   // a pull-down's first item is its title
    using K = milk::InputMenuItem::Kind;
    for (const milk::InputMenuItem &it : milk::inputMenu(devices, uid.UTF8String ?: "", name.UTF8String ?: "", access)) {
        if (it.kind == K::AccessOff) [menu addItem:[NSMenuItem separatorItem]];
        NSMenuItem *mi = [[NSMenuItem alloc] initWithTitle:[NSString stringWithUTF8String:it.title.c_str()] ?: @""
                                                    action:nil keyEquivalent:@""];
        mi.enabled = it.enabled;
        mi.state = it.checked ? NSControlStateValueOn : NSControlStateValueOff;
        if (it.enabled && it.kind != K::Heading) {
            mi.target = self;
            mi.action = @selector(mv_listenChosen:);
            if (it.kind == K::Device) mi.representedObject = [NSString stringWithUTF8String:it.uid.c_str()];
            mi.tag = it.kind == K::Device ? 1 : it.kind == K::AccessOff ? 2 : 0;
        }
        [menu addItem:mi];
    }
}

- (void)mv_listenChosen:(NSMenuItem *)item {
    if (item.tag == 2) {
        [MVInputDevices.shared openPrivacySettings];
    } else if (item.tag == 1) {
        NSString *uid = item.representedObject;
        MVSetIdleInput(uid, item.title);
        if ([MVInputDevices.shared access] == milk::MicAccess::Unknown)
            [MVInputDevices.shared requestAccess:^(milk::MicAccess) {}];
    } else {
        MVSetIdleInput(@"", @"");
    }
}

- (void)updateTrackingAreas {
    [super updateTrackingAreas];
    if (!_hoverArea) {
        _hoverArea = [[NSTrackingArea alloc] initWithRect:NSZeroRect
                                                  options:NSTrackingMouseEnteredAndExited | NSTrackingActiveAlways |
                                                          NSTrackingInVisibleRect
                                                    owner:self
                                                 userInfo:nil];
        [self addTrackingArea:_hoverArea];
    }
}

- (void)mouseEntered:(NSEvent *)event {
    _hovering = YES;
    [self mv_updateOpenButton];
}

- (void)mouseExited:(NSEvent *)event {
    _hovering = NO;
    [self mv_updateOpenButton];
}

- (void)mv_openInWindowClicked:(id)sender {
    if (_onOpenInWindow) _onOpenInWindow();
}

- (void)mv_flashText:(NSString *)text {
    NSUInteger token = ++_nameToken;
    _nameLabel.attributedStringValue =
        shadowedString(text, [NSFont systemFontOfSize:13 weight:NSFontWeightMedium], NSTextAlignmentLeft);
    _nameLabel.alphaValue = 1;
    __weak MVVisualizerView *weakSelf = self;
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(kNameShowSeconds * NSEC_PER_SEC)), dispatch_get_main_queue(), ^{
        MVVisualizerView *s = weakSelf;
        if (!s || s->_nameToken != token) return;
        NSTextField *label = s->_nameLabel;
        [NSAnimationContext runAnimationGroup:^(NSAnimationContext *context) {
            context.duration = kNameFadeSeconds;
            label.animator.alphaValue = 0;
        } completionHandler:nil];
    });
}

#pragma mark - Responder / keys

- (BOOL)acceptsFirstResponder { return YES; }

- (void)mouseDown:(NSEvent *)event {
    [self.window makeFirstResponder:self];
    [super mouseDown:event];
}

- (void)keyDown:(NSEvent *)event {
    NSEventModifierFlags mods = event.modifierFlags &
        (NSEventModifierFlagCommand | NSEventModifierFlagControl | NSEventModifierFlagOption);
    if (!_isActiveRenderer || self.window.firstResponder != self || mods != 0) {
        [super keyDown:event];
        return;
    }
    // M marks a drop; it works without presets.
    if ([event.charactersIgnoringModifiers.lowercaseString isEqualToString:@"m"]) {
        if (event.isARepeat) return;
        NSString *text = MVMarkDropNow();
        if (text) [self mv_flashText:text];
        return;
    }
    if (!_cycle || _cycle->empty()) {
        [super keyDown:event];
        return;
    }
    BOOL smooth = [self mv_isAnimating];
    switch (event.keyCode) {
        case 124:   // right arrow
            [self mv_userLoadIndex:_cycle->next() smooth:smooth];
            [[MVStructureFollower shared] noteManualChange];
            return;
        case 123:   // left arrow
            [self mv_userLoadIndex:_cycle->previous() smooth:smooth];
            [[MVStructureFollower shared] noteManualChange];
            return;
        default: break;
    }
    NSString *chars = event.charactersIgnoringModifiers.lowercaseString;
    if ([chars isEqualToString:@"r"]) {
        [self mv_userLoadIndex:_cycle->random() smooth:smooth];
        [[MVStructureFollower shared] noteManualChange];
    } else if ([chars isEqualToString:@"d"]) {
        [self mv_toggleDebug];
    } else if ([chars isEqualToString:@"l"]) {
        g_presetLocked = !g_presetLocked;
        _cycle->setLocked(g_presetLocked);
        [self mv_flashText:g_presetLocked ? @"Preset locked" : @"Preset unlocked"];
    } else {
        [super keyDown:event];
    }
}

#pragma mark - Active renderer

- (void)setActiveRenderer:(BOOL)active {
    BOOL activating = active && !_isActiveRenderer;
    _isActiveRenderer = active;
    if (activating) [self mv_adoptSharedPreset];
    [self mv_updateRenderState];
}

// Main thread. The preset follows the renderer: a view taking over shows the shared
// current preset (g_sharedPreset, recorded by every load) with an instant switch, continues
// the cycle from there and adopts the shared lock. Inactive views never load presets.
- (void)mv_adoptSharedPreset {
    if (_shutDown || !_cycle || _cycle->empty()) return;
    _cycle->setLocked(g_presetLocked);
    [self mv_importShown];
    NSString *shared = g_sharedPreset;
    int idx = _cycle->indexOf(shared.UTF8String ?: "");
    BOOL adopt = idx >= 0 && milk::shouldAdoptSharedPreset((_currentPresetPath ?: @"").UTF8String ?: "",
                                                           shared.UTF8String ?: "") &&
                 _cycle->setCurrent(idx);
    if (!adopt && !_needsInitialLoad) return;
    if (!_pm) {
        _needsInitialLoad = YES;   // the first layer draw creates projectM and loads it
        return;
    }
    _needsInitialLoad = NO;
    [self mv_loadIndex:_cycle->current() smooth:NO];
}

#pragma mark - Layer callbacks (main thread)

- (void)mv_layerCreatedContext:(CGLContextObj)ctx {
    if (ctx == _cgl) return;
    NSString *reload = nil;
    if (_cgl) {
        if (_pm) reload = _currentPresetPath;
        [self mv_destroyProjectM];   // lives in the old context
        CGLReleaseContext(_cgl);
    }
    _cgl = CGLRetainContext(ctx);
    if (reload) {
        _currentPresetPath = nil;
        _needsInitialLoad = YES;     // reloaded once projectM exists in the new context
    }
}

- (void)mv_layerReleasingContext:(CGLContextObj)ctx {
    if (ctx != _cgl) return;
    if (_pm && _currentPresetPath) _needsInitialLoad = YES;
    _currentPresetPath = nil;
    [self mv_destroyProjectM];
    CGLReleaseContext(_cgl);
    _cgl = NULL;
}

- (BOOL)mv_layerCanDraw {
    if (_shutDown || g_mvShutDown.load()) return NO;
    switch ([self mv_currentState]) {
        case milk::RenderState::Render:
        case milk::RenderState::Settle: return YES;
        case milk::RenderState::Frozen: return _frozenFramePending;
        case milk::RenderState::Off: return _offClearPending;
    }
    return NO;
}

// Core Animation has made ctx current, locked it and bound its target framebuffer.
- (void)mv_layerDrawInContext:(CGLContextObj)ctx {
    if (_shutDown || g_mvShutDown.load()) return;
    if (ctx != _cgl) [self mv_layerCreatedContext:ctx];
    milk::AudioSource source = milk::AudioSource::Playback;
    milk::RenderState state = [self mv_currentStateWithSource:&source];

    CGFloat scale = _glLayer.contentsScale > 0 ? _glLayer.contentsScale : 1.0;
    NSSize sz = _glLayer.bounds.size;
    size_t w = (size_t)MAX(sz.width * scale, 1.0), h = (size_t)MAX(sz.height * scale, 1.0);

    if (state == milk::RenderState::Off) {
        _offClearPending = NO;
        glClearColor(0, 0, 0, 1);
        glClear(GL_COLOR_BUFFER_BIT);
        return;
    }
    if (!_pm) [self mv_createProjectMWidth:w height:h];
    if (!_pm) {
        glClearColor(0, 0, 0, 1);
        glClear(GL_COLOR_BUFFER_BIT);
        return;
    }
    if (w != _pmWidth || h != _pmHeight) {
        _pmWidth = w;
        _pmHeight = h;
        projectm_set_window_size(_pm, w, h);
        _resizedThisFrame = YES;
    }
    if (state == milk::RenderState::Frozen) _frozenFramePending = NO;
    [self mv_noteSource:source contextLocked:YES];
    [self mv_drawFrameWithState:state];
}

// Inside a layer draw (context current and locked).
- (void)mv_createProjectMWidth:(size_t)w height:(size_t)h {
    _pm = projectm_create();
    if (_pm) {
        projectm_set_preset_duration(_pm, kPresetDurationSeconds);
        [self mv_applyTransitionSettings];
        projectm_set_preset_switch_failed_event_callback(_pm, MVPresetSwitchFailed, (__bridge void *)self);
        projectm_set_preset_switch_requested_event_callback(_pm, MVPresetSwitchRequested, (__bridge void *)self);
        projectm_set_window_size(_pm, w, h);
        _hasPunch = projectm_mv_has_punch_transition(_pm) ? YES : NO;
        static BOOL loggedNoPunch = NO;
        if (!_hasPunch && !loggedNoPunch && !g_mvShutDown.load()) {
            loggedNoPunch = YES;
            FB2K_console_formatter() << "[MilkDrop Visualizer] Drop punch shader unavailable; drops use a hard cut";
        }
        _pmWidth = w;
        _pmHeight = h;
        if (!_fade.create() && !g_mvShutDown.load())
            FB2K_console_formatter() << "[MilkDrop Visualizer] Dim and flash overlay could not be created";
        if (_scannedFolder) {
            const char *paths[] = { _scannedFolder.fileSystemRepresentation };
            projectm_set_texture_search_paths(_pm, paths, 1);
        }
    } else if (!g_mvShutDown.load()) {
        FB2K_console_formatter() << "[MilkDrop Visualizer] projectM could not initialise OpenGL";
    }
    if (_pm && _needsInitialLoad) {
        // Load outside the layer draw: preset loads take the context lock themselves.
        __weak MVVisualizerView *weakSelf = self;
        dispatch_async(dispatch_get_main_queue(), ^{ [weakSelf mv_initialLoad]; });
    }
}

// Main thread. The follower makes the changes: it follows the playing track. While the input
// device drives, the follower keeps the paused track's director but steps aside (timer and beat cuts).
- (BOOL)mv_followerDrives {
    return _following && !_sourceIsInput;
}

// Context current and locked (inside a layer draw, or under ScopedCGL).
- (void)mv_applyTransitionSettings {
    if (!_pm) return;
    projectm_set_soft_cut_duration(_pm, MVBlendSeconds());
    projectm_set_hard_cut_enabled(_pm, (MVChangeOnBeat() && ![self mv_followerDrives]) ? true : false);   // the follower cuts itself
    projectm_set_hard_cut_duration(_pm, [self mv_presetDueSeconds]);   // beats only count once a change is due
}

// When the current preset's change is due: interval + its random extra (MilkDrop 2 timing).
- (double)mv_presetDueSeconds {
    return milk::presetDueSeconds(MVAutoAdvanceSeconds(), MVAutoAdvanceRandomSeconds(), _presetRandomUnit);
}

- (void)mv_initialLoad {
    if (_shutDown || !_pm || !_needsInitialLoad || !_cycle || _cycle->empty()) return;
    _needsInitialLoad = NO;
    [self mv_loadIndex:_cycle->current() smooth:NO];
}

// Rebuilds projectM's texture manager (GL calls), so the context must be current.
- (void)mv_applyTextureSearchPath {
    if (!_cgl || !_pm || !_scannedFolder) return;
    ScopedCGL lock(_cgl);
    if (_pm) {
        const char *paths[] = { _scannedFolder.fileSystemRepresentation };
        projectm_set_texture_search_paths(_pm, paths, 1);
    }
}

#pragma mark - Render gate

// Any thread.
- (milk::RenderState)mv_currentState {
    return [self mv_currentStateWithSource:NULL];
}

// Any thread. `source` (optional): what drives the view, the input device only while this view's
// device is open and foobar2000 is not playing. With the device closed the gate is unchanged.
- (milk::RenderState)mv_currentStateWithSource:(milk::AudioSource *)source {
    ViewInputs v;
    {
        std::lock_guard<std::mutex> g(_inputsLock);
        v = _inputs;
    }
    milk::SourceInputs s{(bool)_feed.playing, _feed.secondsSinceStopped, v.inputOpenForView, false, 1e9};
    if (v.inputOpenForView) {   // the capture is read only while this view has it open (any-thread reads)
        MVInputCapture *capture = [MVInputCapture shared];
        s.inputSounding = capture.sounding;
        s.inputSinceStopped = capture.secondsSinceStopped;
    }
    const milk::Activity a = milk::activity(s);
    if (source) *source = a.source;
    milk::RenderInputs in{v.hasWindow, v.viewHidden, v.windowMiniaturized, v.windowOccluded, v.isActiveRenderer,
                          a.playing, a.secondsSinceStopped};
    return milk::renderState(in);
}

// Main thread. Records the source; on a change re-applies the transition settings (beat cuts
// follow mv_followerDrives). `locked`: inside a layer draw (context current and locked).
- (void)mv_noteSource:(milk::AudioSource)source contextLocked:(BOOL)locked {
    const BOOL input = source == milk::AudioSource::Input;
    if (input == _sourceIsInput) return;
    _sourceIsInput = input;
    if (!_cgl || !_pm) return;   // projectM picks the settings up when it is created
    if (locked) {
        [self mv_applyTransitionSettings];
        return;
    }
    ScopedCGL lock(_cgl);
    [self mv_applyTransitionSettings];
}

// Main thread. Asks MVInputCapture for the chosen device while this view could draw (active
// renderer, visible window) and foobar2000 is not playing; otherwise withdraws this view's own
// wish. A view never clears a wish it did not make. With the setting at Nothing and no earlier
// wish, neither MVInputCapture nor MVInputDevices is touched.
- (void)mv_updateInputWish:(const ViewInputs &)v {
    NSString *uid = (_shutDown || g_mvShutDown.load()) ? @"" : MVIdleInputUID();
    NSString *wanted = nil;
    if (uid.length > 0) {
        milk::RenderInputs probe{v.hasWindow, v.viewHidden, v.windowMiniaturized, v.windowOccluded,
                                 v.isActiveRenderer, true, 0};
        const bool canDraw = milk::renderState(probe) != milk::RenderState::Off && _isActiveRenderer;
        const bool playing = _feed.playing;
        bool available = false, denied = false;
        if (canDraw && !playing) {   // device and permission state matter only then
            MVInputDevices *devices = [MVInputDevices shared];
            available = [devices isAvailable:uid];
            denied = [devices access] == milk::MicAccess::Denied;
        }
        if (milk::shouldOpenInput(true, available, denied, canDraw, playing)) wanted = uid;
    }
    if (wanted == _wantedInputUID || [wanted isEqualToString:_wantedInputUID]) return;
    _wantedInputUID = [wanted copy];
    if (wanted) MVInstallInputCaptureHandler();
    [[MVInputCapture shared] setWantedUID:wanted name:wanted ? MVIdleInputName() : nil];
}

// Main thread. Withdraws this view's wish (teardown); no-op when it made none.
- (void)mv_withdrawInputWish {
    if (!_wantedInputUID) return;
    _wantedInputUID = nil;
    [[MVInputCapture shared] setWantedUID:nil name:nil];
    std::lock_guard<std::mutex> g(_inputsLock);
    _inputs.inputOpenForView = false;
}

- (BOOL)mv_isAnimating {
    milk::RenderState s = [self mv_currentState];
    return s == milk::RenderState::Render || s == milk::RenderState::Settle;
}

// Main thread: refresh inputs and start/stop the display link.
- (void)mv_updateRenderState {
    _stateCheckPending.store(false);
    if (_shutDown) return;
    NSWindow *w = self.window;
    ViewInputs v;
    {
        std::lock_guard<std::mutex> g(_inputsLock);
        _inputs.hasWindow = (w != nil);
        _inputs.viewHidden = self.isHiddenOrHasHiddenAncestor;
        _inputs.windowMiniaturized = w.isMiniaturized;
        _inputs.windowOccluded = w ? !(w.occlusionState & NSWindowOcclusionStateVisible) : true;
        _inputs.isActiveRenderer = _isActiveRenderer;
        v = _inputs;
    }
    [self mv_updateInputWish:v];
    {
        const bool inputOpen = _wantedInputUID != nil && [MVInputCapture shared].open;   // main thread only
        std::lock_guard<std::mutex> g(_inputsLock);
        _inputs.inputOpenForView = inputOpen;
    }
    milk::AudioSource source = milk::AudioSource::Playback;
    milk::RenderState state = [self mv_currentStateWithSource:&source];
    [self mv_noteSource:source contextLocked:NO];
    BOOL changed = ((int)state != _lastState);
    _lastState = (int)state;
    _feed.pulling = (state == milk::RenderState::Render && !_sourceIsInput);
    switch (state) {
        case milk::RenderState::Render:
        case milk::RenderState::Settle:
            _frozenShown = NO;
            _dimView.hidden = YES;
            [self mv_startLink];
            if (changed) [self mv_requestLayerDisplay];
            break;
        case milk::RenderState::Off:
            _frozenShown = NO;
            [self mv_stopLink];
            if (changed) {
                _offClearPending = YES;   // one black frame, so a later show never flashes a stale one
                [self mv_requestLayerDisplay];
            }
            break;
        case milk::RenderState::Frozen:
            [self mv_freeze];
            break;
    }
}

- (void)mv_startLink {
    if (_linkRunning) return;
    if (!_link) {
        if (CVDisplayLinkCreateWithActiveCGDisplays(&_link) != kCVReturnSuccess) {
            _link = NULL;
            return;
        }
        if (!_linkCtx) _linkCtx = new LinkContext();
        _linkCtx->view = self;
        CVDisplayLinkSetOutputCallback(_link, MVDisplayLinkCallback, _linkCtx);
        [self mv_pointLinkAtScreen];
    }
    _linkRunning = (CVDisplayLinkStart(_link) == kCVReturnSuccess);
}

- (void)mv_pointLinkAtScreen {
    if (!_link) return;
    NSNumber *screenNumber = self.window.screen.deviceDescription[@"NSScreenNumber"];
    if (screenNumber) CVDisplayLinkSetCurrentCGDisplay(_link, (CGDirectDisplayID)screenNumber.unsignedIntValue);
}

- (void)mv_stopLink {
    if (_linkRunning && _link) CVDisplayLinkStop(_link);
    _linkRunning = NO;
}

// Main thread, state is Frozen: stop the clock, show the dim overlay and request one final display.
- (void)mv_freeze {
    [self mv_stopLink];
    if (_frozenShown) return;
    _frozenShown = YES;
    _dimView.hidden = NO;
    _frozenFramePending = YES;
    [self mv_requestLayerDisplay];
}

#pragma mark - Rendering

// Display link thread (LinkContext lock held): clock only, no GL work.
- (void)mv_tickFromDisplayLink:(uint64_t)hostTime {
    milk::RenderState state = [self mv_currentState];
    if (state == milk::RenderState::Off) {
        [self mv_requestStateCheck];
        return;
    }
    // ~60 Hz cap via a deadline: 120 Hz posts every other tick, 75-144 Hz stay near 60 fps,
    // 60 Hz and slower post every tick (the tolerance absorbs timestamp jitter).
    if (_nextDueHostTime != 0 && hostTime + _toleranceHostTicks < _nextDueHostTime) return;
    if (_displayPending.exchange(true)) return;   // previous request not yet handled
    uint64_t due = _nextDueHostTime;
    if (due == 0 || hostTime > due + _frameHostTicks) due = hostTime;   // first tick / fell behind
    _nextDueHostTime = due + _frameHostTicks;
    __weak MVVisualizerView *weakSelf = self;
    dispatch_async(dispatch_get_main_queue(), ^{
        MVVisualizerView *s = weakSelf;
        if (!s) return;
        s->_displayPending.store(false);
        if (s->_shutDown) return;
        milk::AudioSource source = milk::AudioSource::Playback;
        milk::RenderState now = [s mv_currentStateWithSource:&source];
        [s mv_noteSource:source contextLocked:NO];
        if (now == milk::RenderState::Render || now == milk::RenderState::Settle) {
            // The input device drives on the timer: the follower keeps the paused track's director.
            if (now == milk::RenderState::Render && s->_isActiveRenderer && !s->_sourceIsInput) [s mv_followStructure];
            [s mv_requestLayerDisplay];
        } else {
            [s mv_updateRenderState];   // Frozen -> final display + stop; Off -> stop
        }
    });
}

- (void)mv_requestStateCheck {
    if (_stateCheckPending.exchange(true)) return;
    __weak MVVisualizerView *weakSelf = self;
    dispatch_async(dispatch_get_main_queue(), ^{ [weakSelf mv_updateRenderState]; });
}

// Inside a layer draw (context current and locked, target framebuffer bound).
// Feeds audio (or silence) and renders one frame; the layer flushes. Render takes the
// input device's frames while it drives (_sourceIsInput), otherwise foobar2000's.
- (void)mv_drawFrameWithState:(milk::RenderState)state {
    if (state == milk::RenderState::Render) {
        size_t frames = 0;
        const BOOL got = _sourceIsInput ? [[MVInputCapture shared] copyLatestStereoFrames:_audio frames:&frames]
                                        : [_feed copyLatestStereoFrames:_audio frames:&frames];
        if (got) {
            size_t maxFrames = projectm_pcm_get_max_samples();
            if (maxFrames == 0) maxFrames = frames;
            for (size_t off = 0; off < frames; off += maxFrames) {
                size_t n = MIN(maxFrames, frames - off);
                projectm_pcm_add_float(_pm, _audio.data() + off * 2, (unsigned)n, PROJECTM_STEREO);
            }
        }
    } else {
        projectm_pcm_add_float(_pm, _silence.data(), (unsigned)kSilenceFrames, PROJECTM_STEREO);
    }
    const uint64_t t0 = mach_absolute_time();
    projectm_opengl_render_frame(_pm);
    const double drawMs = [self mv_secondsFromHostTicks:mach_absolute_time() - t0] * 1000.0;
    [self mv_noteDrawMilliseconds:drawMs state:state];
    if (_isActiveRenderer) {
        // While the input device drives, the follower's dim and flash (paused track) are not drawn.
        const vj::Visual v = _sourceIsInput ? vj::Visual{} : [[MVStructureFollower shared] visual];
        // The follower only decides in Render; a flash must not freeze on a paused frame.
        _fade.draw(v.dim, state == milk::RenderState::Render ? v.flash : 0.0f);   // nothing when both are 0
    }
}

// Inside a layer draw. Steady frames (Render state, a preset showing, no blend or punch
// running, no resize for this frame) feed the slow-preset timer; a Slow verdict is acted
// on once per load, outside the draw (the change loads a preset under the CGL lock).
- (void)mv_noteDrawMilliseconds:(double)drawMs state:(milk::RenderState)state {
    const double now = CACurrentMediaTime();
    const bool steady = state == milk::RenderState::Render && _currentPresetPath != nil && !_resizedThisFrame &&
                        now >= _transitionUntil;
    _resizedThisFrame = NO;
    _drawTimer.add(now, drawMs, steady);
    if (_slowHandled || !_isActiveRenderer || _drawTimer.verdict() != milk::DrawVerdict::Slow) return;
    _slowHandled = YES;
    NSString *path = _currentPresetPath;
    const double ms = _drawTimer.averageMs();
    __weak MVVisualizerView *weakSelf = self;
    dispatch_async(dispatch_get_main_queue(), ^{ [weakSelf mv_skipSlowPreset:path ms:ms]; });
}

// Main thread (outside a layer draw). Remembers the preset as slow, excludes it in every
// view and moves on with a normal blend (counted as a manual change by the follower).
// A locked preset stays on screen; it is skipped from the next change on. While following,
// a drop too close for the blend to finish before its cut replaces the preset instead
// (the cut would force-finish the blend with a visible jump).
- (void)mv_skipSlowPreset:(NSString *)path ms:(double)ms {
    if (_shutDown || g_mvShutDown.load() || !_cycle || _cycle->empty()) return;
    const int slowIdx = _cycle->indexOf(path.UTF8String ?: "");
    if (slowIdx < 0) return;   // a rescan replaced the list
    const std::string rel = milk::presetPathInFolders(path.UTF8String ?: "", _cycleFolders);
    if (rel.empty()) {
        static BOOL loggedNoRelative = NO;
        if (!loggedNoRelative && !g_mvShutDown.load()) {
            loggedNoRelative = YES;
            FB2K_console_formatter() << "[MilkDrop Visualizer] Slow preset outside the preset folder, not remembered: "
                                     << path.UTF8String;
        }
        return;
    }
    // A load that landed in between only cancels the change; the verdict is still recorded.
    const BOOL showing = [path isEqualToString:_currentPresetPath ?: @""];
    // Pick the next preset while the slow one is still current, as any change would.
    MVStructureFollower *follower = [MVStructureFollower shared];
    const BOOL following = follower.following && !_sourceIsInput;   // the input device drives on the timer
    const double dropLead = _hasPunch ? vj::punchHardCutLead(_loadTimes.seconds(), vj::kMaxFrameLeadSeconds)
                                      : _loadTimes.seconds();
    const BOOL deferToDrop =
        following && milk::shouldDeferSlowSkip([follower secondsToNextDrop], MVBlendSeconds(), dropLead);
    const BOOL change = showing && !g_presetLocked && !deferToDrop;
    int idx = change ? (following ? _cycle->nextInSameGroup() : _cycle->next()) : -1;
    MVAddSlowPreset([NSString stringWithUTF8String:rel.c_str()] ?: @"");   // posts the change: every view re-applies
    [self mv_applyExclusions];
    if (!g_mvShutDown.load())
        FB2K_console_formatter() << "[MilkDrop Visualizer] Skipping slow preset " << path.lastPathComponent.UTF8String
                                 << " (" << [NSString stringWithFormat:@"%.1f", ms].UTF8String << " ms per frame)"
                                 << (showing && !g_presetLocked && deferToDrop ? ", the next drop replaces it" : "");
    if (!change) return;
    if (idx < 0 || _cycle->isExcluded(idx)) idx = _cycle->current();
    if (idx < 0 || idx == slowIdx) return;   // nothing else usable: keep it
    [self mv_loadIndex:idx smooth:YES];
    if (following) [follower noteManualChange];
}

// Missing textures OR the stored slow list -> the cycle's exclusions (the missing-texture
// ones alone when together they would exclude everything). Returns the count.
- (size_t)mv_applyExclusions {
    if (!_cycle || !_scanPaths || _missingTextures.size() != _cycle->size()) return 0;
    std::vector<std::string> slow;
    for (NSString *rel in MVSlowPresets()) slow.push_back(rel.UTF8String ?: "");
    return milk::applyPresetExclusions(*_cycle, _missingTextures, milk::slowFlags(*_scanPaths, _cycleFolders, slow));
}

// Main thread, once per frame while this view renders (Render state, active renderer):
// asks the follower for a decision and carries it out. Also tracks whether the
// follower runs, which turns projectM's beat cuts off and on.
- (void)mv_followStructure {
    if (_shutDown || g_mvShutDown.load()) return;
    MVStructureFollower *follower = [MVStructureFollower shared];
    // Drops play the punch: asked early by the load time, the punch lead-in and one
    // frame, so the punch's switch point (not its start) lands on the drop. Without
    // the punch shader drops are plain hard cuts with the plain load lead.
    const double now = CACurrentMediaTime();
    const double frameSeconds = _lastFollowTime > 0 ? now - _lastFollowTime : 0;
    _lastFollowTime = now;
    const double lead = _hasPunch ? vj::punchHardCutLead(_loadTimes.seconds(), frameSeconds) : _loadTimes.seconds();
    const vj::Decision d = [follower updateWithHardCutLead:lead];
    const BOOL following = follower.following;
    if (following != _following) {
        _following = following;
        if (_cgl && _pm) {
            ScopedCGL lock(_cgl);
            [self mv_applyTransitionSettings];
        }
    }
    if (d.action == vj::Action::None) return;
    if (g_presetLocked || !_cycle || _cycle->empty()) {
        // Consumed without a change; no flash without its cut.
        if (d.reason == vj::Reason::BiggestDrop) [follower cancelFlash];
        return;
    }
    // The VJ picks for itself: a new family on a new section, otherwise another
    // preset of the current family. The shuffle and similar settings stay with
    // the timer and the keys.
    const int idx = d.newFamily ? _cycle->nextInOtherGroup() : _cycle->nextInSameGroup();
    // A drop (HardCut) is a short punch transition rather than a bare cut
    // (a bare cut when the punch shader is unavailable).
    const BOOL hardCut = d.action == vj::Action::HardCut;
    const BOOL punch = hardCut && _hasPunch;
    const BOOL smooth = !hardCut || punch;
    _blendOverride = punch ? vj::kPunchSeconds : !smooth ? 0 : d.longBlend ? vj::kLongBlendSeconds : MVBlendSeconds();
    _punchOverride = punch;
    [self mv_loadIndex:idx smooth:smooth];
    _blendOverride = 0;
    _punchOverride = NO;
}

#pragma mark - Window tracking

- (void)viewWillMoveToWindow:(NSWindow *)newWindow {
    [super viewWillMoveToWindow:newWindow];
    for (id o in _windowObservers) [[NSNotificationCenter defaultCenter] removeObserver:o];
    [_windowObservers removeAllObjects];
}

- (void)viewDidMoveToWindow {
    [super viewDidMoveToWindow];
    NSWindow *w = self.window;
    [_housekeeping invalidate];
    _housekeeping = nil;
    if (w && !_shutDown) {
        __weak MVVisualizerView *weakSelf = self;
        NSNotificationCenter *nc = [NSNotificationCenter defaultCenter];
        for (NSNotificationName name in @[NSWindowDidChangeOcclusionStateNotification,
                                          NSWindowDidMiniaturizeNotification,
                                          NSWindowDidDeminiaturizeNotification]) {
            [_windowObservers addObject:[nc addObserverForName:name object:w queue:[NSOperationQueue mainQueue]
                                                    usingBlock:^(NSNotification *) {
                MVVisualizerView *s = weakSelf;
                [s mv_updateRenderState];
                if (s.onVisibilityChanged) s.onVisibilityChanged();
            }]];
        }
        [_windowObservers addObject:[nc addObserverForName:NSWindowDidChangeScreenNotification object:w
                                                     queue:[NSOperationQueue mainQueue]
                                                usingBlock:^(NSNotification *) { [weakSelf mv_screenChanged]; }]];
        _housekeeping = [NSTimer timerWithTimeInterval:kHousekeepingInterval repeats:YES block:^(NSTimer *) {
            [weakSelf mv_housekeeping];
        }];
        [[NSRunLoop mainRunLoop] addTimer:_housekeeping forMode:NSRunLoopCommonModes];
        [self mv_updateContentsScale];
        [self mv_pointLinkAtScreen];
        if (_isActiveRenderer) [w makeFirstResponder:self];
    }
    [self mv_updateRenderState];
    if (_onVisibilityChanged) _onVisibilityChanged();
}

- (void)viewDidHide {
    [super viewDidHide];
    [self mv_updateRenderState];
    if (_onVisibilityChanged) _onVisibilityChanged();
}

- (void)viewDidUnhide {
    [super viewDidUnhide];
    [self mv_updateRenderState];
    if (_onVisibilityChanged) _onVisibilityChanged();
}

- (void)mv_screenChanged {
    [self mv_pointLinkAtScreen];
    [self mv_updateContentsScale];
    [self mv_requestLayerDisplay];
    [self mv_updateRenderState];
}

- (void)mv_housekeeping {
    if (_shutDown) return;
    [self mv_refreshDebug];
    if (![self mv_isAnimating] || !_cycle || _cycle->empty()) return;
    _secondsOnPreset += kHousekeepingInterval;
    MVSaveShown(false);
    MVStructureFollower *follower = [MVStructureFollower shared];
    // The structure drives the changes, except while the input device drives (the timer runs).
    if (!_sourceIsInput && (follower.following || follower.holdingTimer)) return;
    if (_cycle->shouldAutoAdvance(_secondsOnPreset, milk::autoAdvanceDeadline([self mv_presetDueSeconds], MVChangeOnBeat())))
        [self mv_loadIndex:_cycle->next() smooth:YES];
}

#pragma mark - Presets

- (void)reloadPresets {
    if (_shutDown || g_mvShutDown.load()) return;
    NSString *folder = MVEnsurePresetFolder();
    _scannedFolder = folder;
    NSUInteger generation = ++_scanGeneration;
    NSString *shownPath = MVShownFilePath();
    BOOL wantFeatures = MVSimilarPresets() && MVSimilarBy() == MVSimilarBySettings;
    __weak MVVisualizerView *weakSelf = self;
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{
        auto paths = std::make_shared<std::vector<std::string>>();
        milk::TextureIndex textures;
        NSURL *root = [NSURL fileURLWithPath:folder isDirectory:YES];
        NSDirectoryEnumerator *e = [[NSFileManager defaultManager]
                       enumeratorAtURL:root
            includingPropertiesForKeys:@[NSURLIsRegularFileKey]
                               options:NSDirectoryEnumerationSkipsHiddenFiles
                          errorHandler:^BOOL(NSURL *, NSError *) { return YES; }];
        for (NSURL *url in e) {
            NSString *ext = url.pathExtension.lowercaseString;
            BOOL preset = [ext isEqualToString:@"milk"] || [ext isEqualToString:@"prjm"];
            const char *p = url.path.UTF8String;
            if (!p) continue;
            std::string texBase = preset ? std::string() : milk::textureBaseName(p);
            if (!preset && texBase.empty()) continue;
            NSNumber *isFile = nil;
            [url getResourceValue:&isFile forKey:NSURLIsRegularFileKey error:nil];
            if (!isFile.boolValue) continue;
            if (preset) paths->push_back(p);
            else textures.add(texBase);   // same files projectM's texture search finds
        }
        auto r = std::make_shared<ScanResult>();
        r->paths = std::make_shared<std::vector<std::string>>(milk::sortPresetPaths(std::move(*paths)));
        std::string folderUTF8 = folder.UTF8String ?: "";
        r->hashes = milk::presetPathHashes(*r->paths, folderUTF8);
        r->folderHash = milk::fnv1a64(folderUTF8);
        r->resolvedFolder = [root URLByResolvingSymlinksInPath].path.UTF8String ?: "";
        NSData *file = [NSData dataWithContentsOfFile:shownPath];
        if (file.length) milk::deserializeShown(std::string((const char *)file.bytes, file.length), r->folderHash, r->stored);

        // One read per preset: missing textures (whole file) and, when wanted, settings features.
        const auto &list = *r->paths;
        r->missingTextures.assign(list.size(), false);
        std::vector<milk::PresetFeatures> feats(wantFeatures ? list.size() : 0);
        std::string buf;
        for (size_t i = 0; i < list.size(); i++) {
            if (g_mvShutDown.load()) return;
            if (!MVReadPreset(list[i], buf, milk::kTextureCheckMaxBytes)) continue;
            r->missingTextures[i] = milk::presetNeedsMissingTexture(buf, textures);
            if (wantFeatures)
                feats[i] = milk::parsePresetFeatures(buf.size() > milk::kFeatureReadBytes ? buf.substr(0, milk::kFeatureReadBytes) : buf);
        }
        if (wantFeatures) r->features = milk::normalizePresetFeatures(feats);
        dispatch_async(dispatch_get_main_queue(), ^{
            [weakSelf mv_applyScan:r generation:generation folder:folder];
        });
    });
}

- (void)mv_applyScan:(std::shared_ptr<ScanResult>)r
          generation:(NSUInteger)generation
              folder:(NSString *)folder {
    if (generation != _scanGeneration || _shutDown || g_mvShutDown.load()) return;
    [self mv_applyTextureSearchPath];

    uint32_t seed = (uint32_t)(uint64_t)([NSDate date].timeIntervalSince1970 * 1000.0);
    auto sorted = r->paths;
    _cycle = std::make_unique<milk::PresetCycle>(*sorted, seed);
    _scanPaths = sorted;
    _missingTextures = r->missingTextures;
    _cycleFolders = {r->resolvedFolder, folder.UTF8String ?: ""};
    const size_t skipped = [self mv_applyExclusions];
    if (skipped > 0) {
        // A preset can be both slow and missing textures: count each reason over the
        // presets actually excluded (the slow list is dropped when it would leave nothing).
        std::vector<std::string> slowList;
        for (NSString *rel in MVSlowPresets()) slowList.push_back(rel.UTF8String ?: "");
        const std::vector<bool> slow = milk::slowFlags(*_scanPaths, _cycleFolders, slowList);
        unsigned missing = 0, slowCount = 0;
        for (size_t i = 0; i < _cycle->size(); i++) {
            if (!_cycle->isExcluded((int)i)) continue;
            if (i < _missingTextures.size() && _missingTextures[i]) missing++;
            if (i < slow.size() && slow[i]) slowCount++;
        }
        FB2K_console_formatter() << "[MilkDrop Visualizer] Skipping " << (unsigned)skipped << " presets (" << missing
                                 << " with missing textures, " << slowCount << " slow)";
    }
    if (!r->features.empty()) _cycle->setFeatures(std::move(r->features), milk::kFeatureCount);
    _shuffle = MVShuffle();
    _cycle->setShuffle(_shuffle);
    _cycle->setSimilar(MVSimilarPresets());
    _cycle->setSimilarBySettings(MVSimilarBy() == MVSimilarBySettings);
    _cycle->setLocked(g_presetLocked);
    _featuresPending = NO;
    _pathHashes = std::make_shared<std::vector<uint64_t>>(std::move(r->hashes));
    _folderHash = r->folderHash;
    if (!g_shown.loaded || g_shown.folderHash != _folderHash) {
        // First list for this folder: take the file (empty when it was for another folder).
        g_shown.loaded = true;
        g_shown.folderHash = _folderHash;
        g_shown.hashes = r->stored;
        g_shown.dirty = false;
    }
    [self mv_importShown];
    [self mv_requestFeaturesIfNeeded];

    if (_cycle->empty()) {
        _presetMessage = [NSString stringWithFormat:@"No presets yet — put MilkDrop presets (.milk) in %@",
                                                    folder.stringByAbbreviatingWithTildeInPath];
        [self mv_refreshMessage];
        if (_currentPresetPath) {
            _currentPresetPath = nil;
            [self mv_loadPath:@"idle://" smooth:NO];   // back to projectM's idle preset
        }
        return;
    }
    _presetMessage = nil;
    [self mv_refreshMessage];

    if (_currentPresetPath) {
        int keep = _cycle->indexOf(_currentPresetPath.UTF8String ?: "");
        if (keep >= 0 && _cycle->setCurrent(keep)) return;   // still showing a preset from the new list
    }
    int last = _cycle->indexOf(g_sharedPreset.UTF8String ?: "");
    int idx;
    if (last >= 0 && _cycle->setCurrent(last)) idx = last;
    else if (last >= 0 && _cycle->isExcluded(last)) idx = _cycle->stepToUsable(last);   // next usable one, not a failure
    else idx = _cycle->startPick();   // first load of this run (or a new folder): not shown before
    if (!_pm || !_isActiveRenderer) {
        _needsInitialLoad = YES;   // the first layer draw creates projectM and loads it
        return;
    }
    [self mv_loadIndex:idx smooth:(_currentPresetPath != nil)];
}

// Similar-by-settings: reads the start of every preset on a background queue and
// hands the normalised feature table to the cycle. Until then it uses folders.
- (void)mv_requestFeaturesIfNeeded {
    if (!_cycle || _cycle->empty() || _cycle->hasFeatures() || _featuresPending || !_scanPaths) return;
    if (!_cycle->similar() || !_cycle->similarBySettings()) return;
    _featuresPending = YES;
    NSUInteger generation = _scanGeneration;
    auto paths = _scanPaths;
    __weak MVVisualizerView *weakSelf = self;
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{
        uint64_t t0 = mach_absolute_time();
        std::vector<milk::PresetFeatures> feats(paths->size());
        std::string buf;
        for (size_t i = 0; i < paths->size(); i++) {
            if (g_mvShutDown.load()) return;
            FILE *f = fopen((*paths)[i].c_str(), "rb");
            if (!f) continue;   // neutral row
            buf.resize(milk::kFeatureReadBytes);
            size_t n = fread(&buf[0], 1, buf.size(), f);
            fclose(f);
            buf.resize(n);
            feats[i] = milk::parsePresetFeatures(buf);
        }
        auto table = std::make_shared<std::vector<float>>(milk::normalizePresetFeatures(feats));
        double ms = [weakSelf mv_secondsFromHostTicks:mach_absolute_time() - t0] * 1000.0;
        size_t count = paths->size();
        dispatch_async(dispatch_get_main_queue(), ^{
            MVVisualizerView *strongSelf = weakSelf;
            if (strongSelf) [strongSelf mv_applyFeatures:table generation:generation count:count ms:ms];
        });
    });
}

- (void)mv_applyFeatures:(std::shared_ptr<std::vector<float>>)table
              generation:(NSUInteger)generation
                   count:(size_t)count
                      ms:(double)ms {
    if (generation != _scanGeneration || _shutDown || g_mvShutDown.load()) return;   // a rescan took over
    _featuresPending = NO;
    if (!_cycle || _cycle->size() != count) return;
    _cycle->setFeatures(std::move(*table), milk::kFeatureCount);
    FB2K_console_formatter() << "[MilkDrop Visualizer] Preset settings read for " << (unsigned)count
                             << " presets in " << (unsigned)llround(ms) << " ms";
}

// Shared shown set -> this view's cycle (same folder only).
- (void)mv_importShown {
    if (!_cycle || !_pathHashes || !g_shown.loaded || g_shown.folderHash != _folderHash) return;
    _cycle->setShown(milk::mapShownHashes(*_pathHashes, g_shown.hashes));
    _exportedShownVersion = _cycle->shownVersion();
}

// This view's cycle -> shared shown set, saved within kShownSaveInterval.
- (void)mv_exportShown {
    if (!_cycle || !_pathHashes || !g_shown.loaded || g_shown.folderHash != _folderHash) return;
    if (_cycle->shownVersion() == _exportedShownVersion) return;
    _exportedShownVersion = _cycle->shownVersion();
    g_shown.hashes = milk::shownHashesFor(*_pathHashes, _cycle->shownIndices());
    g_shown.dirty = true;
    MVSaveShown(false);
}

- (void)mv_configChanged {
    if (_shutDown || g_mvShutDown.load()) return;
    [self mv_refreshListenTitleIfShown];
    if (![MVPresetFolder() isEqualToString:_scannedFolder ?: @""]) {
        [self reloadPresets];
        [self mv_updateRenderState];   // the idle input setting may have changed
        return;
    }
    BOOL shuffle = MVShuffle();
    if (shuffle != _shuffle) {
        _shuffle = shuffle;
        if (_cycle) _cycle->setShuffle(shuffle);
    }
    if (_cycle) {
        [self mv_applyExclusions];   // the slow list changed (a skip or "Forget slow presets")
        _cycle->setSimilar(MVSimilarPresets());
        _cycle->setSimilarBySettings(MVSimilarBy() == MVSimilarBySettings);
        [self mv_requestFeaturesIfNeeded];
    }
    if (_cgl && _pm) {
        ScopedCGL lock(_cgl);
        [self mv_applyTransitionSettings];
    }
    [self mv_updateRenderState];   // the idle input setting may have changed
}

// Key-triggered load: blends over MilkDrop's shorter user blend time.
- (void)mv_userLoadIndex:(int)idx smooth:(BOOL)smooth {
    _userBlend = YES;
    [self mv_loadIndex:idx smooth:smooth];
    _userBlend = NO;
}

// Main thread (outside a layer draw). Loads idx, skipping presets that fail to load.
- (void)mv_loadIndex:(int)idx smooth:(BOOL)smooth {
    if (!_cycle || _shutDown) return;
    if (!_pm) {
        _needsInitialLoad = YES;
        return;
    }
    for (size_t attempt = 0; attempt <= _cycle->size() && idx >= 0; attempt++) {
        NSString *path = [NSString stringWithUTF8String:_cycle->pathAt(idx).c_str()];
        if (path.length && [self mv_loadPath:path smooth:smooth]) {
            [self mv_presetDidLoad:path];
            return;
        }
        if (_syncFailMessage && !g_mvShutDown.load())
            FB2K_console_formatter() << "[MilkDrop Visualizer] Preset failed: " << path.lastPathComponent.UTF8String
                                     << " (" << _syncFailMessage.UTF8String << ")";
        idx = _cycle->skipFailed(idx);
    }
}

// Main thread (outside a layer draw). Returns NO when projectM reported the load as failed.
- (BOOL)mv_loadPath:(NSString *)path smooth:(BOOL)smooth {
    if (!_cgl || !_pm) return NO;
    ScopedCGL lock(_cgl);
    _syncFailed = NO;
    _syncFailMessage = nil;
    _loadingSync = YES;
    // projectM reads the soft-cut duration when the transition starts (inside this load).
    const double blendSeconds = _blendOverride > 0 ? _blendOverride
                              : _userBlend     ? milk::kUserBlendSeconds
                                               : MVBlendSeconds();
    projectm_set_soft_cut_duration(_pm, blendSeconds);
    // Set per load and cleared after it, so a failed load never leaves the punch for a later blend.
    projectm_mv_set_next_transition_punch(_pm, _punchOverride && smooth);
    const uint64_t t0 = mach_absolute_time();
    projectm_load_preset_file(_pm, path.fileSystemRepresentation, smooth ? true : false);
    const double seconds = [self mv_secondsFromHostTicks:mach_absolute_time() - t0];
    projectm_mv_set_next_transition_punch(_pm, false);
    _loadingSync = NO;
    _transitionUntil = CACurrentMediaTime() + (smooth ? blendSeconds : 0);   // slow-preset timing skips the blend
    _loadTimes.add(seconds);
    _lastLoadMs = seconds * 1000.0;
    [[MVStructureFollower shared] noteLoadMilliseconds:_lastLoadMs];
    return !_syncFailed;
}

- (double)mv_secondsFromHostTicks:(uint64_t)ticks {
    static mach_timebase_info_data_t tb;
    if (tb.denom == 0) mach_timebase_info(&tb);
    return (double)ticks * tb.numer / tb.denom / 1.0e9;
}

- (void)mv_presetDidLoad:(NSString *)path {
    _currentPresetPath = path;
    [self mv_exportShown];
    _secondsOnPreset = 0;
    _drawTimer.reset(CACurrentMediaTime());
    _slowHandled = NO;
    _presetRandomUnit = arc4random_uniform(1000001) / 1000000.0;
    if (_cgl && _pm) {
        ScopedCGL lock(_cgl);
        projectm_set_hard_cut_duration(_pm, [self mv_presetDueSeconds]);
    }
    g_sharedPreset = path ?: @"";
    // A frozen view repaints its still frame with the new preset.
    if (!_linkRunning && [self mv_currentState] == milk::RenderState::Frozen) {
        _frozenFramePending = YES;
        [self mv_requestLayerDisplay];
    }
}

// Called by projectM under the CGL lock on the main thread: synchronously inside
// mv_loadPath, or for errors surfacing later during a layer draw.
- (void)mv_presetFailed:(const char *)file message:(const char *)message {
    if (_loadingSync) {
        _syncFailed = YES;
        _syncFailMessage = [NSString stringWithUTF8String:message ?: ""] ?: @"";
        return;
    }
    NSString *path = [NSString stringWithUTF8String:file ?: ""];
    __weak MVVisualizerView *weakSelf = self;
    dispatch_async(dispatch_get_main_queue(), ^{ [weakSelf mv_handleLateFailure:path]; });
}

// Called by projectM inside render_frame (main thread, during the layer draw). Preset
// loads take the context lock themselves, so the change is deferred to the next turn.
- (void)mv_presetSwitchRequested:(bool)isHardCut {
    if (!isHardCut) return;   // timed switches come from PresetCycle, not projectM
    __weak MVVisualizerView *weakSelf = self;
    dispatch_async(dispatch_get_main_queue(), ^{ [weakSelf mv_beatChange]; });
}

// A beat: blend to the next preset. Resets the auto-advance timer (mv_presetDidLoad).
- (void)mv_beatChange {
    if (_shutDown || g_mvShutDown.load() || !_cycle) return;
    if ([self mv_followerDrives]) return;   // a beat request queued before the follower took over
    if (!milk::acceptBeatChange(MVChangeOnBeat(), _isActiveRenderer && [self mv_isAnimating], !_cycle->empty(),
                                g_presetLocked, _secondsOnPreset, [self mv_presetDueSeconds]))
        return;
    [self mv_loadIndex:_cycle->next() smooth:YES];
}

- (void)mv_handleLateFailure:(NSString *)path {
    if (_shutDown || !_cycle || _cycle->empty()) return;
    if (![path isEqualToString:_currentPresetPath ?: @""]) return;   // only the preset we think is showing matters
    int idx = _cycle->indexOf(path.UTF8String ?: "");
    if (idx < 0) return;
    if (!g_mvShutDown.load())
        FB2K_console_formatter() << "[MilkDrop Visualizer] Preset failed: " << path.lastPathComponent.UTF8String;
    [self mv_loadIndex:_cycle->skipFailed(idx) smooth:NO];
}

@end

void MVVisualizerShutdownAll(void) {
    g_mvShutDown.store(true);
    [[MVTrackAnalyzer shared] shutdown];   // aborts a decode blocked inside the SDK
    [[MVStructureFollower shared] shutdown];   // play callback, director
    MVSaveShown(true);
    for (MVVisualizerView *view in g_liveViews.allObjects) [view mv_shutdown];
}
