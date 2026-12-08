#include "../fb2k_sdk.h"
#include "../../../../shared/common_about.h"
#include "../../../../shared/version.h"

#import "../UI/LibraryShellController.h"

COMPONENT_ABOUT(
    "Library Shell",
    LIBRARY_SHELL_VERSION,
    "Streaming-style shell for foobar2000 macOS\n\n"
    "Library sidebar with playlist, album and artist pages, hosting\n"
    "Album Grid inside a single layout element."
);

VALIDATE_COMPONENT_FILENAME("foo_library_shell.component");

// {66531224-87ED-4A8F-A869-C99A43D6B1B4}
extern const GUID g_guid_library_shell;
const GUID g_guid_library_shell = {
    0x66531224, 0x87ED, 0x4A8F,
    {0xA8, 0x69, 0xC9, 0x9A, 0x43, 0xD6, 0xB1, 0xB4}
};

namespace {
    class library_shell_ui_element : public ui_element_mac {
    public:
        service_ptr instantiate(service_ptr arg) override {
            @autoreleasepool {
                LibraryShellController* controller = [[LibraryShellController alloc] init];
                return fb2k::wrapNSObject(controller);
            }
        }

        bool match_name(const char* name) override {
            return strcmp(name, "Library Shell") == 0 ||
                   strcmp(name, "library_shell") == 0;
        }

        fb2k::stringRef get_name() override {
            return fb2k::makeString("Library Shell");
        }

        GUID get_guid() override {
            return g_guid_library_shell;
        }
    };

    FB2K_SERVICE_FACTORY(library_shell_ui_element);
}

#import "ShellPlaylistCallbacks.h"

class library_shell_init : public initquit {
public:
    void on_init() override {
        console::info("[Library Shell] Component initialized");
    }

    void on_quit() override {
        SVPlaylistCallbacksShutdown();
    }
};

FB2K_SERVICE_FACTORY(library_shell_init);
