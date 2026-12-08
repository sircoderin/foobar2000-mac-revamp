#include "../fb2k_sdk.h"
#include "../../../../shared/common_about.h"
#include "../../../../shared/version.h"

#import "../UI/PlayerBarController.h"
#import "../Core/ArtworkFetcher.h"
#import "PlayerBarShortcuts.h"
#import "PVSpectrumFeed.h"
#import "PVResume.h"

COMPONENT_ABOUT(
    "Player Bar",
    PLAYER_BAR_VERSION,
    "Now Playing panel for foobar2000 macOS\n\n"
    "Features:\n"
    "- Large album art with rounded corners\n"
    "- Track metadata display (title, artist, album, genre)\n"
    "- Progress bar with elapsed/remaining time\n"
    "- Selection-aware: shows selected track when not playing\n"
    "- Technical info (codec, bitrate, sample rate)\n"
    "- Dark mode and glass effect support"
);

VALIDATE_COMPONENT_FILENAME("foo_player_bar.component");

namespace {
    // {D7A3E5B1-4F8C-2D6E-9B1A-3C5D7E8F0A2B}
    static const GUID g_guid_player_bar = {
        0xD7A3E5B1, 0x4F8C, 0x2D6E,
        {0x9B, 0x1A, 0x3C, 0x5D, 0x7E, 0x8F, 0x0A, 0x2B}
    };

    class player_bar_ui_element : public ui_element_mac {
    public:
        service_ptr instantiate(service_ptr arg) override {
            @autoreleasepool {
                PlayerBarController* controller = [[PlayerBarController alloc] init];
                PlayerBarCallbackManager::instance().registerController(controller);
                return fb2k::wrapNSObject(controller);
            }
        }

        bool match_name(const char* name) override {
            return strcmp(name, "Player Bar") == 0 ||
                   strcmp(name, "player_bar") == 0;
        }

        fb2k::stringRef get_name() override {
            return fb2k::makeString("Player Bar");
        }

        GUID get_guid() override {
            return g_guid_player_bar;
        }
    };

    FB2K_SERVICE_FACTORY(player_bar_ui_element);
}

class player_bar_init : public initquit {
public:
    void on_init() override {
        console::info("[Player Bar] Component initialized");
        PlayerBarShortcuts_install();
        PVResume_onInit();
    }

    void on_quit() override {
        PVResume_onQuit();
        PlayerBarShortcuts_uninstall();
        [PVSpectrumFeed shutdownShared];
    }
};

FB2K_SERVICE_FACTORY(player_bar_init);
