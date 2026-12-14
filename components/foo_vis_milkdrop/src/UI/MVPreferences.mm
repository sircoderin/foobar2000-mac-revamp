//
//  MVPreferences.mm
//  foo_vis_milkdrop
//

#import "MVPreferences.h"
#include "../fb2k_sdk.h"
#import "../Integration/MVConfig.h"
#import "../Integration/MVInputDevices.h"
#import "../../../../shared/PreferencesCommon.h"
#include "../Core/TransitionCore.h"

static const double kMVMinAdvance = 5.0;
static const double kMVMaxAdvance = 300.0;

@interface MVPrefsFlippedView : NSView
@end
@implementation MVPrefsFlippedView
- (BOOL)isFlipped { return YES; }
@end

@interface MVPreferences () <NSTextFieldDelegate> {
    NSTextField *_folderField;
    NSPopUpButton *_listenPopup;
    NSButton *_forgetSlowButton;
    NSTextField *_secondsField;
    NSStepper *_stepper;
    NSTextField *_randField;
    NSStepper *_randStepper;
    NSButton *_shuffleCheck;
    NSButton *_similarCheck;
    NSPopUpButton *_similarByPopup;
    NSButton *_beatCheck;
    NSButton *_followCheck;
    NSPopUpButton *_pacePopup;
    NSButton *_flashCheck;
    NSTextField *_blendField;
    NSStepper *_blendStepper;
}
@end

@implementation MVPreferences

- (instancetype)init {
    return [super initWithNibName:nil bundle:nil];
}

- (void)dealloc {
    [[NSNotificationCenter defaultCenter] removeObserver:self];
}

- (NSString *)preferencesTitle { return @"MilkDrop Visualizer"; }

- (void)loadView {
    self.view = [[MVPrefsFlippedView alloc] initWithFrame:NSMakeRect(0, 0, 520, 560)];
    [self buildUI];
    [self refresh];
    [self rebuildListenPopup];
    [[NSNotificationCenter defaultCenter] addObserver:self selector:@selector(configChanged:)
                                                 name:MVConfigDidChangeNotification object:nil];
    [[NSNotificationCenter defaultCenter] addObserver:self selector:@selector(devicesChanged:)
                                                 name:MVInputDevicesDidChangeNotification object:nil];
}

- (void)buildUI {
    CGFloat x = JLPrefsLeftMargin;
    CGFloat y = 10;

    NSTextField *title = JLCreatePreferencesTitle(@"MilkDrop Visualizer");
    title.frame = NSMakeRect(x, y, 400, 20);
    [self.view addSubview:title];
    y += 32;

    NSTextField *listenNote = JLCreateHelperText(@"When foobar2000 isn't playing, listen to:");
    listenNote.frame = NSMakeRect(x, y, 480, 16);
    [self.view addSubview:listenNote];
    y += 20;

    _listenPopup = [[NSPopUpButton alloc] initWithFrame:NSMakeRect(x + JLPrefsLabelWidth, y, 270, 24) pullsDown:NO];
    _listenPopup.target = self;
    _listenPopup.action = @selector(listenChanged:);
    [self.view addSubview:_listenPopup];
    y += 38;

    NSTextField *folderLabel = JLCreateLabel(@"Preset folder:");
    folderLabel.frame = NSMakeRect(x, y + 2, JLPrefsLabelWidth, 17);
    [self.view addSubview:folderLabel];
    _folderField = [[NSTextField alloc] initWithFrame:NSMakeRect(x + JLPrefsLabelWidth, y, 270, 22)];
    _folderField.delegate = self;
    _folderField.target = self;
    _folderField.action = @selector(folderCommitted:);
    _folderField.lineBreakMode = NSLineBreakByTruncatingMiddle;
    [self.view addSubview:_folderField];
    NSButton *choose = [NSButton buttonWithTitle:@"Choose…" target:self action:@selector(chooseFolder:)];
    choose.frame = NSMakeRect(x + JLPrefsLabelWidth + 278, y - 2, 90, 26);
    [self.view addSubview:choose];
    y += 30;

    _forgetSlowButton = [NSButton buttonWithTitle:@"Forget slow presets (0)" target:self action:@selector(forgetSlow:)];
    _forgetSlowButton.frame = NSMakeRect(x + JLPrefsLabelWidth, y - 2, 200, 26);
    _forgetSlowButton.toolTip = @"Presets too slow to draw smoothly are skipped. Forget them to try them again.";
    [self.view addSubview:_forgetSlowButton];
    y += 38;

    _followCheck = [NSButton checkboxWithTitle:@"Follow the music's structure" target:self action:@selector(followChanged:)];
    _followCheck.frame = NSMakeRect(x + JLPrefsLabelWidth, y, 250, 20);
    [self.view addSubview:_followCheck];
    y += 26;

    NSTextField *paceLabel = JLCreateLabel(@"Pace:");
    paceLabel.frame = NSMakeRect(x + JLPrefsLabelWidth + 18, y + 3, 70, 17);
    [self.view addSubview:paceLabel];
    _pacePopup = [[NSPopUpButton alloc] initWithFrame:NSMakeRect(x + JLPrefsLabelWidth + 90, y, 160, 24) pullsDown:NO];
    [_pacePopup addItemsWithTitles:@[@"Calmer", @"Default", @"Busier"]];
    _pacePopup.target = self;
    _pacePopup.action = @selector(paceChanged:);
    [self.view addSubview:_pacePopup];
    y += 30;

    _flashCheck = [NSButton checkboxWithTitle:@"Flash on the biggest drop" target:self action:@selector(flashChanged:)];
    _flashCheck.frame = NSMakeRect(x + JLPrefsLabelWidth + 18, y, 250, 20);
    [self.view addSubview:_flashCheck];
    y += 36;

    // Fallback: one note heads the controls that only apply when the structure can't be followed.
    NSTextField *timerNote = JLCreateHelperText(@"When the structure can't be followed:");
    timerNote.frame = NSMakeRect(x, y, 480, 16);
    [self.view addSubview:timerNote];
    y += 22;

    _shuffleCheck = [NSButton checkboxWithTitle:@"Shuffle presets" target:self action:@selector(shuffleChanged:)];
    _shuffleCheck.frame = NSMakeRect(x + JLPrefsLabelWidth, y, 250, 20);
    [self.view addSubview:_shuffleCheck];
    y += 28;

    _similarCheck = [NSButton checkboxWithTitle:@"Keep to similar presets" target:self action:@selector(similarChanged:)];
    _similarCheck.frame = NSMakeRect(x + JLPrefsLabelWidth, y, 250, 20);
    [self.view addSubview:_similarCheck];
    y += 26;

    NSTextField *byLabel = JLCreateLabel(@"Similar by:");
    byLabel.frame = NSMakeRect(x + JLPrefsLabelWidth + 18, y + 3, 70, 17);
    [self.view addSubview:byLabel];
    _similarByPopup = [[NSPopUpButton alloc] initWithFrame:NSMakeRect(x + JLPrefsLabelWidth + 90, y, 160, 24) pullsDown:NO];
    [_similarByPopup addItemsWithTitles:@[@"Style folder", @"Preset settings"]];
    _similarByPopup.target = self;
    _similarByPopup.action = @selector(similarByChanged:);
    [self.view addSubview:_similarByPopup];
    y += 34;

    NSTextField *advLabel = JLCreateLabel(@"Auto-advance (s):");
    advLabel.frame = NSMakeRect(x, y + 2, JLPrefsLabelWidth, 17);
    [self.view addSubview:advLabel];
    _secondsField = [[NSTextField alloc] initWithFrame:NSMakeRect(x + JLPrefsLabelWidth, y, 60, 22)];
    _secondsField.delegate = self;
    _secondsField.target = self;
    _secondsField.action = @selector(secondsCommitted:);
    [self.view addSubview:_secondsField];
    _stepper = [[NSStepper alloc] initWithFrame:NSMakeRect(x + JLPrefsLabelWidth + 64, y - 1, 19, 27)];
    _stepper.minValue = kMVMinAdvance;
    _stepper.maxValue = kMVMaxAdvance;
    _stepper.increment = 1;
    _stepper.valueWraps = NO;
    _stepper.target = self;
    _stepper.action = @selector(stepperChanged:);
    [self.view addSubview:_stepper];
    y += 32;

    NSTextField *randLabel = JLCreateLabel(@"Random extra (s):");
    randLabel.frame = NSMakeRect(x, y + 2, JLPrefsLabelWidth, 17);
    [self.view addSubview:randLabel];
    _randField = [[NSTextField alloc] initWithFrame:NSMakeRect(x + JLPrefsLabelWidth, y, 60, 22)];
    _randField.delegate = self;
    _randField.target = self;
    _randField.action = @selector(randCommitted:);
    [self.view addSubview:_randField];
    _randStepper = [[NSStepper alloc] initWithFrame:NSMakeRect(x + JLPrefsLabelWidth + 64, y - 1, 19, 27)];
    _randStepper.minValue = milk::kAutoAdvanceRandomMinSeconds;
    _randStepper.maxValue = milk::kAutoAdvanceRandomMaxSeconds;
    _randStepper.increment = 1;
    _randStepper.valueWraps = NO;
    _randStepper.target = self;
    _randStepper.action = @selector(randStepperChanged:);
    [self.view addSubview:_randStepper];
    y += 32;

    _beatCheck = [NSButton checkboxWithTitle:@"Change preset on the beat" target:self action:@selector(beatChanged:)];
    _beatCheck.frame = NSMakeRect(x + JLPrefsLabelWidth, y, 250, 20);
    [self.view addSubview:_beatCheck];
    y += 34;

    NSTextField *blendLabel = JLCreateLabel(@"Blend (s):");
    blendLabel.frame = NSMakeRect(x, y + 2, JLPrefsLabelWidth, 17);
    [self.view addSubview:blendLabel];
    _blendField = [[NSTextField alloc] initWithFrame:NSMakeRect(x + JLPrefsLabelWidth, y, 60, 22)];
    _blendField.delegate = self;
    _blendField.target = self;
    _blendField.action = @selector(blendCommitted:);
    [self.view addSubview:_blendField];
    _blendStepper = [[NSStepper alloc] initWithFrame:NSMakeRect(x + JLPrefsLabelWidth + 64, y - 1, 19, 27)];
    _blendStepper.minValue = milk::kBlendMinSeconds;
    _blendStepper.maxValue = milk::kBlendMaxSeconds;
    _blendStepper.increment = 0.5;
    _blendStepper.valueWraps = NO;
    _blendStepper.target = self;
    _blendStepper.action = @selector(blendStepperChanged:);
    [self.view addSubview:_blendStepper];
    y += 40;

    NSTextField *note = JLCreateHelperText(@"Get presets: https://github.com/projectM-visualizer/presets-cream-of-the-crop");
    note.selectable = YES;
    note.frame = NSMakeRect(x, y, 480, 16);
    [self.view addSubview:note];
}

- (void)refresh {
    [self refreshForce:NO];
    [self rebuildListenPopup];
}

// Text fields being edited are left alone unless force is set (commit paths).
- (void)refreshForce:(BOOL)force {
    if (force || !_folderField.currentEditor)
        _folderField.stringValue = [MVPresetFolder() stringByAbbreviatingWithTildeInPath];
    NSUInteger slow = MVSlowPresets().count;
    _forgetSlowButton.title = [NSString stringWithFormat:@"Forget slow presets (%lu)", (unsigned long)slow];
    _forgetSlowButton.enabled = slow > 0;
    double s = MVAutoAdvanceSeconds();
    if (force || !_secondsField.currentEditor)
        _secondsField.integerValue = (NSInteger)llround(s);
    _stepper.doubleValue = s;
    double r = MVAutoAdvanceRandomSeconds();
    if (force || !_randField.currentEditor)
        _randField.integerValue = (NSInteger)llround(r);
    _randStepper.doubleValue = r;
    _shuffleCheck.state = MVShuffle() ? NSControlStateValueOn : NSControlStateValueOff;
    _similarCheck.state = MVSimilarPresets() ? NSControlStateValueOn : NSControlStateValueOff;
    [_similarByPopup selectItemAtIndex:(MVSimilarBy() == MVSimilarBySettings) ? 1 : 0];
    _similarByPopup.enabled = MVSimilarPresets();
    BOOL follow = MVFollowStructure();
    _followCheck.state = follow ? NSControlStateValueOn : NSControlStateValueOff;
    [_pacePopup selectItemAtIndex:MVPace()];
    _pacePopup.enabled = follow;
    _flashCheck.state = MVFlashBiggestDrop() ? NSControlStateValueOn : NSControlStateValueOff;
    _flashCheck.enabled = follow;
    _beatCheck.state = MVChangeOnBeat() ? NSControlStateValueOn : NSControlStateValueOff;
    double b = MVBlendSeconds();
    if (force || !_blendField.currentEditor)
        _blendField.stringValue = [NSString stringWithFormat:@"%.1f", b];
    _blendStepper.doubleValue = b;
}

- (void)configChanged:(NSNotification *)n { [self refresh]; }

- (void)viewWillAppear {
    [super viewWillAppear];
    [self rebuildListenPopup];
}

- (void)devicesChanged:(NSNotification *)n { [self rebuildListenPopup]; }

// Same items as the hover menu, minus the heading (the helper text above is the heading).
- (void)rebuildListenPopup {
    NSString *uid = MVIdleInputUID() ?: @"";
    NSString *name = MVIdleInputName() ?: @"";
    const std::vector<milk::InputDevice> devices = [MVInputDevices.shared devices];
    const milk::MicAccess access = [MVInputDevices.shared access];
    NSMenu *menu = _listenPopup.menu;
    menu.autoenablesItems = NO;
    [menu removeAllItems];
    using K = milk::InputMenuItem::Kind;
    NSMenuItem *selected = nil;
    for (const milk::InputMenuItem &it : milk::inputMenu(devices, uid.UTF8String ?: "", name.UTF8String ?: "", access)) {
        if (it.kind == K::Heading) continue;
        if (it.kind == K::AccessOff) [menu addItem:[NSMenuItem separatorItem]];
        NSMenuItem *mi = [[NSMenuItem alloc] initWithTitle:[NSString stringWithUTF8String:it.title.c_str()] ?: @""
                                                    action:nil keyEquivalent:@""];
        mi.enabled = it.enabled;
        mi.tag = it.kind == K::Device ? 1 : it.kind == K::AccessOff ? 2 : 0;
        if (it.kind == K::Device) mi.representedObject = [NSString stringWithUTF8String:it.uid.c_str()];
        [menu addItem:mi];
        if (it.checked) selected = mi;
    }
    [_listenPopup selectItem:selected ?: menu.itemArray.firstObject];
}

- (void)listenChanged:(NSPopUpButton *)sender {
    NSMenuItem *item = sender.selectedItem;
    if (item.tag == 2) {
        [MVInputDevices.shared openPrivacySettings];
        [self rebuildListenPopup];   // back to the current choice
    } else if (item.tag == 1) {
        MVSetIdleInput(item.representedObject, item.title);
        if ([MVInputDevices.shared access] == milk::MicAccess::Unknown)
            [MVInputDevices.shared requestAccess:^(milk::MicAccess) {}];
    } else {
        MVSetIdleInput(@"", @"");
    }
}

- (void)commitFolder {
    NSString *path = [_folderField.stringValue stringByExpandingTildeInPath];
    if (path.length) MVSetPresetFolder(path);
    [self refreshForce:YES];
}

- (void)commitSeconds {
    double v = _secondsField.doubleValue;
    v = MIN(MAX(round(v), kMVMinAdvance), kMVMaxAdvance);
    MVSetAutoAdvanceSeconds(v);
    [self refreshForce:YES];
}

- (void)commitRand {
    MVSetAutoAdvanceRandomSeconds(round(_randField.doubleValue));   // clamped to 0-30 by the setter
    [self refreshForce:YES];
}

- (void)randCommitted:(id)sender { [self commitRand]; }

- (void)randStepperChanged:(id)sender {
    MVSetAutoAdvanceRandomSeconds(_randStepper.doubleValue);
    [self refreshForce:YES];
}

- (void)commitBlend {
    MVSetBlendSeconds(round(_blendField.doubleValue * 10.0) / 10.0);   // clamped to 1-10 by the setter
    [self refreshForce:YES];
}

- (void)controlTextDidEndEditing:(NSNotification *)obj {
    if (obj.object == _folderField) [self commitFolder];
    else if (obj.object == _secondsField) [self commitSeconds];
    else if (obj.object == _blendField) [self commitBlend];
    else if (obj.object == _randField) [self commitRand];
}

- (void)blendCommitted:(id)sender { [self commitBlend]; }

- (void)blendStepperChanged:(id)sender {
    MVSetBlendSeconds(_blendStepper.doubleValue);
    [self refreshForce:YES];
}

- (void)followChanged:(id)sender {
    MVSetFollowStructure(_followCheck.state == NSControlStateValueOn);
    [self refresh];
}

- (void)paceChanged:(id)sender {
    MVSetPace(_pacePopup.indexOfSelectedItem);
}

- (void)flashChanged:(id)sender {
    MVSetFlashBiggestDrop(_flashCheck.state == NSControlStateValueOn);
}

- (void)beatChanged:(id)sender {
    MVSetChangeOnBeat(_beatCheck.state == NSControlStateValueOn);
}

- (void)forgetSlow:(id)sender {
    MVForgetSlowPresets();   // posts the change: the views re-apply their exclusions
    [self refresh];
}

- (void)folderCommitted:(id)sender { [self commitFolder]; }
- (void)secondsCommitted:(id)sender { [self commitSeconds]; }

- (void)stepperChanged:(id)sender {
    MVSetAutoAdvanceSeconds(_stepper.doubleValue);
    [self refresh];
}

- (void)shuffleChanged:(id)sender {
    MVSetShuffle(_shuffleCheck.state == NSControlStateValueOn);
}

- (void)similarChanged:(id)sender {
    MVSetSimilarPresets(_similarCheck.state == NSControlStateValueOn);
    [self refresh];
}

- (void)similarByChanged:(id)sender {
    MVSetSimilarBy(_similarByPopup.indexOfSelectedItem == 1 ? MVSimilarBySettings : MVSimilarByFolder);
}

- (void)chooseFolder:(id)sender {
    NSOpenPanel *panel = [NSOpenPanel openPanel];
    panel.canChooseDirectories = YES;
    panel.canChooseFiles = NO;
    panel.allowsMultipleSelection = NO;
    panel.directoryURL = [NSURL fileURLWithPath:MVPresetFolder()];
    if ([panel runModal] == NSModalResponseOK && panel.URL.path.length) {
        MVSetPresetFolder(panel.URL.path);
        [self refresh];
    }
}

@end

namespace {
    // uuidgen: 628B70AD-FFA3-4C09-876F-8DAEAA111E36
    static const GUID guid_mv_preferences = {
        0x628b70ad, 0xffa3, 0x4c09,
        {0x87, 0x6f, 0x8d, 0xae, 0xaa, 0x11, 0x1e, 0x36}
    };

    class mv_preferences_page : public preferences_page {
    public:
        service_ptr instantiate() override {
            return fb2k::wrapNSObject([[MVPreferences alloc] init]);
        }
        const char* get_name() override { return "MilkDrop Visualizer"; }
        GUID get_guid() override { return guid_mv_preferences; }
        GUID get_parent_guid() override { return preferences_page::guid_display; }
    };

    FB2K_SERVICE_FACTORY(mv_preferences_page);
}
