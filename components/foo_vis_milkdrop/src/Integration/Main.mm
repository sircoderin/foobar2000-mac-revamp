#include "../fb2k_sdk.h"
#include "../../../../shared/common_about.h"
#include "../../../../shared/version.h"
#import "../UI/MVVisualizerView.h"
#import "../UI/MVPanelController.h"
#import "../UI/MVWindowController.h"
#import "MVInputCapture.h"
#import "MVInputDevices.h"

#include <projectM-4/core.h>
#include <projectM-4/memory.h>

COMPONENT_ABOUT(
    "MilkDrop Visualizer",
    MILKDROP_VISUALIZER_VERSION,
    "MilkDrop visualizer for foobar2000 macOS\n\n"
    "Renders MilkDrop presets with libprojectM (LGPL 2.1, bundled)."
);

VALIDATE_COMPONENT_FILENAME("foo_vis_milkdrop.component");

namespace {
    // Shared with Library Shell (kSVGuidMilkDrop there).
    static const GUID kMVGuidMilkDrop = {
        0x6d2f8a41, 0x3c1e, 0x4b7a,
        {0x9e, 0x52, 0x1f, 0x84, 0xc3, 0x6a, 0x0d, 0xb7}
    };

    // ui_element_mac has no description field; kept for reference / future SDK use.
    [[maybe_unused]] static const char kMVElementDescription[] = "MilkDrop visualizer (projectM)";

    class milkdrop_ui_element : public ui_element_mac {
    public:
        service_ptr instantiate(service_ptr arg) override {
            @autoreleasepool {
                NSDictionary<NSString*, NSString*>* params = nil;
                if (arg.is_valid()) {
                    id obj = fb2k::unwrapNSObject(arg);
                    if ([obj isKindOfClass:[NSDictionary class]]) params = obj;
                }
                MVPanelController* controller = [[MVPanelController alloc] initWithParams:params];
                return fb2k::wrapNSObject(controller);
            }
        }

        bool match_name(const char* name) override {
            return strcmp(name, "MilkDrop Visualizer") == 0 ||
                   strcmp(name, "milkdrop_visualizer") == 0;
        }

        fb2k::stringRef get_name() override {
            return fb2k::makeString("MilkDrop Visualizer");
        }

        GUID get_guid() override {
            return kMVGuidMilkDrop;
        }
    };

    FB2K_SERVICE_FACTORY(milkdrop_ui_element);

    class milkdrop_init : public initquit {
    public:
        void on_init() override {
            char* version = projectm_get_version_string();
            FB2K_console_formatter() << "[MilkDrop Visualizer] projectM " << (version ? version : "?");
            projectm_free_string(version);
            [[MVWindowController shared] install];   // fb2k.toggleVisualizerWindow (Library Shell ⇧⌥⌘V)
        }

        // Before services die: stop display links, destroy projectM, release the visualisation streams.
        // The window's view goes first so no panel is handed rendering mid-quit.
        void on_quit() override {
            [[MVWindowController shared] shutdown];
            MVVisualizerShutdownAll();
            [[MVInputCapture shared] shutdown];
            [[MVInputDevices shared] shutdown];
        }
    };

    FB2K_SERVICE_FACTORY(milkdrop_init);
}
