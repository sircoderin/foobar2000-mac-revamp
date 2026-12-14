#include "TestHarness.h"
#include "../src/Core/InputSourceCore.h"

#include <cmath>
#include <vector>

using namespace milk;

static bool near(double a, double b, double tol) { return std::fabs(a - b) <= tol; }

int main() {
    g_context = "peakDb";
    {
        const float a[] = {0.5f, -1.0f};
        CHECK(near(peakDb(a, 2), 0, 0.01), "full scale is 0 dB");
        const float b[] = {0.001f};
        CHECK(near(peakDb(b, 1), -60, 0.01), "0.001 is -60 dB");
        CHECK(peakDb(nullptr, 4) == -200, "null is -200");
        const float c[] = {0.5f};
        CHECK(peakDb(c, 0) == -200, "empty is -200");
        const float z[] = {0, 0};
        CHECK(peakDb(z, 2) == -200, "silence is -200");
        const float n[] = {NAN, 0.5f};
        CHECK(near(peakDb(n, 2), -6.02, 0.01), "NaN is ignored");
        const float m[] = {0.1f, -0.5f, 0.25f};
        CHECK(near(peakDb(m, 3), -6.02, 0.01), "peak over all samples");
    }

    g_context = "soundClock";
    {
        SoundClock c;
        CHECK(!c.sounding(5), "fresh is not sounding");
        CHECK(c.secondsSinceStopped(5) == 1e9, "fresh has not sounded");
        c.note(10, -30);
        CHECK(c.sounding(10), "sounding at the buffer");
        CHECK(c.sounding(10.9), "sounding within the grace");
        CHECK(!c.sounding(11.0), "not sounding after the grace");
        CHECK(c.secondsSinceStopped(10.5) == 0, "zero while sounding");
        CHECK(near(c.secondsSinceStopped(12.5), 1.5, 1e-9), "counts from the end of the grace");
        c.reset();
        CHECK(!c.sounding(10.5), "reset clears sounding");
        CHECK(c.secondsSinceStopped(12.5) == 1e9, "reset clears the clock");

        SoundClock q;
        q.note(10, -70);
        CHECK(!q.sounding(10), "below the floor never sounds");
        CHECK(q.secondsSinceStopped(10) == 1e9, "below the floor is not recorded");
        q.note(10, kInputSoundFloorDb);
        CHECK(q.sounding(10), "exactly at the floor sounds");
    }

    g_context = "activity";
    {
        SourceInputs in{true, 0, true, true, 0, true};
        Activity a = activity(in);
        CHECK(a.source == AudioSource::Playback && a.playing && a.secondsSinceStopped == 0,
              "playback wins over a sounding input");

        in = {false, 7, true, true, 0, true};
        a = activity(in);
        CHECK(a.source == AudioSource::Input && a.playing && a.secondsSinceStopped == 0, "input sounding");

        in = {false, 7, true, false, 2, true};
        a = activity(in);
        CHECK(a.source == AudioSource::Input && !a.playing && a.secondsSinceStopped == 2,
              "silent input that sounded earlier, input is newer");
        in = {false, 1.5, true, false, 9, true};
        a = activity(in);
        CHECK(a.source == AudioSource::Input && !a.playing && a.secondsSinceStopped == 1.5,
              "silent input that sounded earlier, playback stopped more recently");

        in = {false, 3, true, false, 1e9, false};
        a = activity(in);
        CHECK(a.source == AudioSource::Playback && !a.playing && a.secondsSinceStopped == 3,
              "open input that never sounded leaves playback values");
        in = {false, 1e9, true, false, 1e9, false};
        a = activity(in);
        CHECK(a.source == AudioSource::Playback && !a.playing && a.secondsSinceStopped == 1e9,
              "open input that never sounded, nothing ever played");

        in = {false, 4, false, true, 0, false};
        a = activity(in);
        CHECK(a.source == AudioSource::Playback && !a.playing && a.secondsSinceStopped == 4,
              "closed input leaves playback values");
        in = {false, 1e9, false, false, 0, false};
        a = activity(in);
        CHECK(a.source == AudioSource::Playback && !a.playing && a.secondsSinceStopped == 1e9,
              "closed input, nothing ever played");
    }

    g_context = "shouldWantInput";
    {
        CHECK(shouldWantInput(true, true, false, 1.0), "all conditions met, exactly at the delay");
        CHECK(shouldWantInput(true, true, false, 1e9), "nothing ever played");
        CHECK(!shouldWantInput(true, true, false, 0.99), "inside the delay");
        CHECK(!shouldWantInput(false, true, false, 5), "no device chosen");
        CHECK(!shouldWantInput(true, false, false, 5), "view cannot draw");
        CHECK(!shouldWantInput(true, true, true, 5), "foobar2000 is playing");
        CHECK(!shouldWantInput(true, true, true, 0), "foobar2000 is playing, just now");
    }

    g_context = "inputMenu";
    {
        const std::vector<InputDevice> devs = {{"uid1", "Built-in Microphone"}, {"uid2", "BlackHole 2ch"}};
        using K = InputMenuItem::Kind;

        auto m = inputMenu(devs, "uid2", "BlackHole 2ch", MicAccess::Granted);
        CHECK_EQ(m.size(), 4, "heading, nothing, two devices");
        CHECK(m[0].kind == K::Heading && !m[0].enabled && m[0].title == "When foobar2000 isn't playing, listen to:",
              "heading");
        CHECK(m[1].kind == K::Nothing && m[1].title == "Nothing" && m[1].uid.empty() && !m[1].checked && m[1].enabled,
              "nothing unchecked");
        CHECK(m[2].kind == K::Device && m[2].uid == "uid1" && m[2].title == "Built-in Microphone" && !m[2].checked &&
                  m[2].enabled,
              "first device");
        CHECK(m[3].kind == K::Device && m[3].uid == "uid2" && m[3].title == "BlackHole 2ch" && m[3].checked,
              "second device checked");

        m = inputMenu(devs, "", "", MicAccess::Denied);
        CHECK_EQ(m.size(), 4, "nothing chosen adds nothing, even when denied");
        CHECK(m[1].checked, "nothing checked");

        m = inputMenu(devs, "gone", "BlackHole 2ch", MicAccess::Granted);
        CHECK_EQ(m.size(), 5, "missing item appended");
        CHECK(m[4].kind == K::Missing && m[4].title == "BlackHole 2ch (unavailable)" && m[4].checked &&
                  !m[4].enabled && m[4].uid.empty(),
              "missing item");
        CHECK(!m[1].checked && !m[2].checked && !m[3].checked, "nothing else checked");

        m = inputMenu(devs, "uid2", "BlackHole 2ch", MicAccess::Denied);
        CHECK_EQ(m.size(), 5, "access item appended");
        CHECK(m[4].kind == K::AccessOff && m[4].enabled && m[4].uid.empty() &&
                  m[4].title == "Microphone access is off. Open Privacy Settings\xE2\x80\xA6",
              "access item");

        m = inputMenu(devs, "gone", "Old", MicAccess::Denied);
        CHECK_EQ(m.size(), 6, "missing then access");
        CHECK(m[4].kind == K::Missing && m[5].kind == K::AccessOff, "order");

        m = inputMenu(devs, "uid2", "BlackHole 2ch", MicAccess::Unknown);
        CHECK_EQ(m.size(), 4, "unknown access adds nothing");
    }

    g_context = "listenButtonTitle";
    {
        const std::vector<InputDevice> devs = {{"uid1", "Built-in Microphone"}, {"uid2", "BlackHole 2ch"}};
        CHECK(listenButtonTitle(devs, "", "", MicAccess::Denied) == "Listen: Nothing", "nothing");
        CHECK(listenButtonTitle(devs, "uid2", "BlackHole 2ch", MicAccess::Denied) == "Listen: microphone access off",
              "denied beats the rest");
        CHECK(listenButtonTitle(devs, "gone", "Old Name", MicAccess::Denied) == "Listen: microphone access off",
              "denied beats missing");
        CHECK(listenButtonTitle(devs, "gone", "Old Name", MicAccess::Granted) == "Listen: Old Name (unavailable)",
              "missing");
        CHECK(listenButtonTitle(devs, "uid2", "stale name", MicAccess::Granted) == "Listen: BlackHole 2ch",
              "name from the list");
        CHECK(listenButtonTitle(devs, "uid1", "", MicAccess::Unknown) == "Listen: Built-in Microphone", "unknown access");
    }

    TEST_MAIN_END();
}
