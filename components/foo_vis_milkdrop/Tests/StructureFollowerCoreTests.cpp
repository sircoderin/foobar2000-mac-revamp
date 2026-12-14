#include "TestHarness.h"
#include "../src/Core/StructureFollowerCore.h"

#include <string>

int main() {
    g_context = "gate";
    {
        using vj::TimerReason;
        CHECK(vj::gateTrack(false, 200) == TimerReason::FollowingOff, "following off keeps the timer");
        CHECK(vj::gateTrack(true, 0) == TimerReason::Stream, "zero length is a stream");
        CHECK(vj::gateTrack(true, -1) == TimerReason::Stream, "negative length is a stream");
        CHECK(vj::gateTrack(true, 1200.5) == TimerReason::TooLong, "over 20 min keeps the timer");
        CHECK(vj::gateTrack(true, 1200) == TimerReason::Analysing, "exactly 20 min is analysed");
        CHECK(vj::gateTrack(true, 40) == TimerReason::Analysing, "short track is analysed");
    }

    g_context = "holdoff";
    {
        using vj::TimerReason;
        CHECK(vj::holdingTimer(TimerReason::Analysing, 0), "held at the start");
        CHECK(vj::holdingTimer(TimerReason::Analysing, 4.9), "held before 5 s");
        CHECK(!vj::holdingTimer(TimerReason::Analysing, 5.0), "released at 5 s");
        CHECK(!vj::holdingTimer(TimerReason::NoSteadyKick, 1), "not held once analysis ended");
        CHECK(!vj::holdingTimer(TimerReason::None, 1), "not held while following");
    }

    g_context = "clamp";   // Review Focus 4: repeated or jittering positions
    {
        vj::PositionClamp c;
        CHECK(!c.has(), "empty at first");
        CHECK(c.apply(10.0) == 10.0, "first position passes");
        CHECK(c.apply(10.0) == 10.0, "repeat passes unchanged");
        CHECK(c.apply(9.97) == 10.0, "small backward step held");
        CHECK(c.apply(10.02) == 10.02, "forward step passes");
        CHECK(c.apply(9.0) == 9.0, "large backward step passes (a seek)");
        CHECK(c.last() == 9.0, "the seek becomes the last position");
        c.reset(30.0);
        CHECK(c.apply(29.99) == 30.0, "reset sets the reference");
        c.clear();
        CHECK(c.apply(5.0) == 5.0, "cleared clamp accepts anything");
    }

    g_context = "pace";
    {
        CHECK(vj::paceFromIndex(0) == vj::Pace::Calmer, "0 calmer");
        CHECK(vj::paceFromIndex(1) == vj::Pace::Default, "1 default");
        CHECK(vj::paceFromIndex(2) == vj::Pace::Busier, "2 busier");
        CHECK(vj::paceFromIndex(7) == vj::Pace::Default, "out of range is default");
        CHECK(std::string(vj::paceName(vj::Pace::Busier)) == "busier", "pace name");
    }

    g_context = "text";
    {
        vj::Status st{56, 8, true, 12.43, vj::Reason::Texture, vj::Pace::Default};
        const std::string t = vj::statusText(st, 38.2);
        CHECK(t == "Bar 57 \xC2\xB7 phrase 9/16 \xC2\xB7 kick on\nNext drop in 12.4 s\nLast change: texture\n"
                   "Pace: default\nPreset load: 38 ms",
              "status text");
        vj::Status none{-1, -1, false, -1, vj::Reason::None, vj::Pace::Calmer};
        const std::string n = vj::statusText(none, -1);
        CHECK(n.find("Bar - ") == 0, "before the first bar");
        CHECK(n.find("No drop ahead") != std::string::npos, "no drop ahead");
        CHECK(n.find("Last change: none") != std::string::npos, "no change yet");
        CHECK(n.find("Preset load: -") != std::string::npos, "no load yet");
        CHECK(vj::timerStatusText(vj::TimerReason::Analysing, 12) == "Timer: analysing\xE2\x80\xA6\nPreset load: 12 ms",
              "timer text");
        CHECK(std::string(vj::timerText(vj::TimerReason::TooLong)) == "Timer: longer than 20 min", "too long");
        CHECK(std::string(vj::timerText(vj::TimerReason::Stream)) == "Timer: stream", "stream");
        CHECK(std::string(vj::timerText(vj::TimerReason::NoSteadyKick)) == "Timer: no steady kick", "no kick");
        CHECK(std::string(vj::timerText(vj::TimerReason::FollowingOff)) == "Timer: following off", "off");
        CHECK(vj::inputStatusText("BlackHole 2ch", 32) ==
                  "Timer: input device\nSource: BlackHole 2ch\nPreset load: 32 ms",
              "input text");
        CHECK(vj::inputStatusText("BlackHole 2ch", -1) ==
                  "Timer: input device\nSource: BlackHole 2ch\nPreset load: -",
              "input text before the first load");
    }

    TEST_MAIN_END();
}
