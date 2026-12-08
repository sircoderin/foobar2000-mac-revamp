#include "TestHarness.h"
#include "../UpNextCore.h"

using namespace upnext;

static PlaybackState fromNP(bool shuffle = false) {
    PlaybackState s;
    s.playing = true; s.playingFromNowPlaying = true;
    s.playingIndex = 3; s.playingPlaylistCount = 10; s.nowPlayingCount = 10;
    s.shuffle = shuffle;
    return s;
}
static PlaybackState fromOther() {
    PlaybackState s;
    s.playing = true; s.playingFromNowPlaying = false;
    s.playingIndex = 5; s.playingPlaylistCount = 12; s.nowPlayingCount = 3;
    return s;
}

static ResumeTrack T(std::string path, uint32_t sub = 0, std::string pl = "", size_t item = kNoIndex) {
    ResumeTrack t; t.path = std::move(path); t.subsong = sub; t.playlist = std::move(pl); t.item = item; return t;
}
static ResumePlaylist P(std::string name, size_t index, std::vector<std::pair<std::string, uint32_t>> items) {
    ResumePlaylist p; p.name = std::move(name); p.index = index; p.items = std::move(items); return p;
}
static ResumeState playingAt(size_t item) {  // "/a.flac" in "Now Playing" at item, 61.25 s, one orphan queued
    ResumeState s; s.hasPlaying = true; s.playing = T("/a.flac", 0, "Now Playing", item);
    s.position = 61.25; s.continuation = "Now Playing"; s.queue = {T("/q.flac")}; return s;
}

int main() {
    g_context = "planEdit NP";
    { EditPlan p = planEdit(Action::PlayNext, fromNP());
      CHECK(!p.copyRemainder, "no copy"); CHECK_EQ(p.insertAt, 4, "insertAt");
      CHECK(!p.useFoobarQueue, "no queue"); CHECK(!p.switchPlayingToNowPlaying, "no switch"); }
    { EditPlan p = planEdit(Action::AddToQueue, fromNP()); CHECK_EQ(p.insertAt, 10, "append"); }
    { EditPlan p = planEdit(Action::PlayNext, fromNP(true)); CHECK(p.useFoobarQueue, "shuffle queue"); }
    { EditPlan p = planEdit(Action::AddToQueue, fromNP(true));
      CHECK(!p.useFoobarQueue, "no queue"); CHECK_EQ(p.insertAt, 10, "append"); }

    g_context = "planEdit other";
    { EditPlan p = planEdit(Action::PlayNext, fromOther());
      CHECK(p.copyRemainder, "copy"); CHECK_EQ(p.copyFrom, 5, "from");
      CHECK(p.switchPlayingToNowPlaying, "switch"); CHECK_EQ(p.insertAt, 1, "insertAt"); }
    { EditPlan p = planEdit(Action::AddToQueue, fromOther()); CHECK_EQ(p.insertAt, 7, "append"); }

    g_context = "planEdit stopped";
    { PlaybackState s; s.nowPlayingCount = 4; s.nowPlayingFocus = 2;
      EditPlan p = planEdit(Action::PlayNext, s);
      CHECK_EQ(p.insertAt, 3, "after focus"); CHECK(!p.copyRemainder, "no copy");
      p = planEdit(Action::AddToQueue, s);
      CHECK_EQ(p.insertAt, 4, "append"); CHECK(!p.copyRemainder, "no copy");
      s.nowPlayingFocus.reset();
      p = planEdit(Action::PlayNext, s);
      CHECK_EQ(p.insertAt, 0, "no focus"); CHECK(!p.copyRemainder, "no copy");
      CHECK(p.focusFirstInserted, "stopped focuses inserted");
      p = planEdit(Action::AddToQueue, s); CHECK(p.focusFirstInserted, "stopped focuses inserted (queue)"); }
    { PlaybackState s; // empty / missing Now Playing
      EditPlan p = planEdit(Action::AddToQueue, s);
      CHECK_EQ(p.insertAt, 0, "empty NP"); CHECK(p.focusFirstInserted, "empty NP focus"); }
    CHECK(!planEdit(Action::AddToQueue, fromNP()).focusFirstInserted, "playing: no focus move");
    CHECK(!planEdit(Action::PlayNext, fromOther()).focusFirstInserted, "playing other: no focus move");

    g_context = "stoppedStartIndex";
    CHECK(!stoppedStartIndex(0, std::nullopt), "empty");
    CHECK(!stoppedStartIndex(0, 3), "empty with focus");
    CHECK(*stoppedStartIndex(5, 3) == 3, "focus");
    CHECK(*stoppedStartIndex(5, std::nullopt) == 0, "no focus");
    CHECK(*stoppedStartIndex(5, 9) == 0, "stale focus");

    g_context = "planQueueRestore";
    {   // Shuffle Play Next: X at np[4] and queued (np,4); playing X must not re-queue it.
        std::vector<SavedQueueEntry> saved = { {0, 4, 0xA, true}, {0, 7, 0xB, true} };
        auto ops = planQueueRestore(saved, 0, 4, {});
        CHECK_EQ(ops.size(), 1, "started skipped");
        CHECK(ops.size() == 1 && ops[0].savedIndex == 1 && ops[0].byLocation, "other kept");
    }
    {   // Only the FIRST matching entry is consumed.
        std::vector<SavedQueueEntry> saved = { {0, 4, 0xA, true}, {0, 4, 0xA, true} };
        auto ops = planQueueRestore(saved, 0, 4, {});
        CHECK(ops.size() == 1 && ops[0].savedIndex == 1, "second duplicate kept");
    }
    {   // Invalid location never matches the started item; restored by handle.
        std::vector<SavedQueueEntry> saved = { {0, 4, 0xA, false} };
        auto ops = planQueueRestore(saved, 0, 4, {});
        CHECK(ops.size() == 1 && !ops[0].byLocation, "by handle");
    }
    {   // No flush happened: everything is still queued -> nothing re-added.
        std::vector<SavedQueueEntry> saved = { {1, 2, 0xA, true}, {kNoIndex, kNoIndex, 0xB, false} };
        std::vector<LiveQueueEntry> live = { {1, 2, 0xA}, {kNoIndex, kNoIndex, 0xB} };
        CHECK(planQueueRestore(saved, 3, 0, live).empty(), "already present");
    }
    {   // Partially present; each live entry matches once.
        std::vector<SavedQueueEntry> saved = { {1, 2, 0xA, true}, {1, 2, 0xA, true}, {1, 5, 0xC, false} };
        std::vector<LiveQueueEntry> live = { {1, 2, 0xA}, {kNoIndex, kNoIndex, 0xC} };
        auto ops = planQueueRestore(saved, kNoIndex, kNoIndex, live);
        CHECK(ops.size() == 1 && ops[0].savedIndex == 1, "one copy restored");
    }
    {   // By-location live entry with same handle does not satisfy a different slot.
        std::vector<SavedQueueEntry> saved = { {1, 2, 0xA, true} };
        std::vector<LiveQueueEntry> live = { {1, 3, 0xA} };
        CHECK_EQ(planQueueRestore(saved, kNoIndex, kNoIndex, live).size(), 1, "different slot");
    }
    {   // Unknown started item: nothing skipped.
        std::vector<SavedQueueEntry> saved = { {0, 4, 0xA, true} };
        CHECK_EQ(planQueueRestore(saved, kNoIndex, kNoIndex, {}).size(), 1, "no skip");
    }

    g_context = "addedFeedbackText";
    CHECK(addedFeedbackText(12, false) == "Added 12 tracks to queue", "queue plural");
    CHECK(addedFeedbackText(1, false) == "Added 1 track to queue", "queue singular");
    CHECK(addedFeedbackText(3, true) == "Playing 3 tracks next", "next plural");
    CHECK(addedFeedbackText(1, true) == "Playing 1 track next", "next singular");

    g_context = "unknown playing index";
    { PlaybackState s = fromNP(); s.playingIndexKnown = false; s.nowPlayingFocus = 7;
      EditPlan p = planEdit(Action::PlayNext, s);
      CHECK_EQ(p.insertAt, 0, "front, not focus"); CHECK(!p.copyRemainder, "no copy");
      p = planEdit(Action::AddToQueue, s); CHECK_EQ(p.insertAt, 10, "append"); }
    { auto r = resolvePlayingIndex(true, 4, 9); CHECK(r && *r == 4, "location wins"); }
    { auto r = resolvePlayingIndex(false, 0, 9); CHECK(r && *r == 9, "found"); }
    { auto r = resolvePlayingIndex(false, 0, std::nullopt); CHECK(!r, "unknown"); }

    g_context = "isShuffleOrderName";
    CHECK(!isShuffleOrderName("Default"), "Default");
    CHECK(!isShuffleOrderName("Repeat (playlist)"), "Repeat playlist");
    CHECK(!isShuffleOrderName("repeat (TRACK)"), "repeat track");
    CHECK(isShuffleOrderName("Shuffle (tracks)"), "tracks");
    CHECK(isShuffleOrderName("Shuffle (albums)"), "albums");
    CHECK(isShuffleOrderName("Shuffle (folders)"), "folders");
    CHECK(isShuffleOrderName("Random"), "random");

    g_context = "buildSections";
    { auto r = buildSections(true, 2, 5);
      CHECK(r.showCurrent && r.nextFrom == 3 && r.nextCount == 2, "mid"); }
    { auto r = buildSections(true, 4, 5);
      CHECK(r.showCurrent && r.nextFrom == 5 && r.nextCount == 0, "last"); }
    { auto r = buildSections(false, 0, 4);
      CHECK(!r.showCurrent && r.nextFrom == 0 && r.nextCount == 4, "stopped"); }
    { auto r = buildSections(false, 0, 0);
      CHECK(!r.showCurrent && r.nextFrom == 0 && r.nextCount == 0, "empty"); }

    g_context = "isDuplicateFoobarMenuItem";
    CHECK(isDuplicateFoobarMenuItem("Play"), "Play");
    CHECK(isDuplicateFoobarMenuItem(" play "), "padded");
    CHECK(isDuplicateFoobarMenuItem("Add to playback queue"), "queue");
    CHECK(isDuplicateFoobarMenuItem("Add to Playback Queue"), "Queue");
    CHECK(!isDuplicateFoobarMenuItem("Play Next"), "Play Next");
    CHECK(!isDuplicateFoobarMenuItem("Add to Queue"), "Add to Queue");
    CHECK(!isDuplicateFoobarMenuItem("Playback Statistics"), "Stats");

    g_context = "resume codec";
    { ResumeState s; s.hasPlaying = true; s.playing = T("/m/a\tb.flac", 2, "Now\nPlaying", 7); s.position = 61.25;
      s.continuation = "Albums"; s.queue = {T("/m/q.mp3"), T("/m/c.flac", 3, "Now Playing", 9)};
      auto d = decodeResumeState(encodeResumeState(s));
      CHECK(d.has_value(), "round trip decodes");
      CHECK(d->hasPlaying && d->playing.path == "/m/a\tb.flac" && d->playing.subsong == 2, "playing path+subsong");
      CHECK(d->playing.playlist == "Now\nPlaying" && d->playing.item == 7, "playing location");
      CHECK_FLOAT_EQ(d->position, 61.25, "position");
      CHECK(d->continuation == "Albums", "continuation");
      CHECK_EQ(d->queue.size(), 2, "queue size");
      CHECK(d->queue[0].playlist.empty() && d->queue[0].item == kNoIndex, "orphan entry");
      CHECK(d->queue[1].subsong == 3 && d->queue[1].playlist == "Now Playing" && d->queue[1].item == 9, "located entry");
      std::string enc = encodeResumeState(s);
      CHECK(!decodeResumeState(enc.substr(0, enc.size() - 4)), "truncated rejected"); }
    { auto d = decodeResumeState(encodeResumeState(ResumeState{}));
      CHECK(d && !d->hasPlaying && d->queue.empty(), "empty state round trips"); }
    { const std::string ok = "resume v1\nplaying\t/a\t0\tNP\t1\npos\t1000\ncont\tNP\nqueue\t/q\t0\t\t-\nend\n";
      CHECK(decodeResumeState(ok).has_value(), "baseline valid");
      auto rep = [&](const std::string& from, const std::string& to) { std::string s = ok; s.replace(s.find(from), from.size(), to); return s; };
      CHECK(!decodeResumeState(rep("pos\t1000", "pos\tabc")), "non-numeric pos");
      CHECK(!decodeResumeState(rep("/a\t0", "/a\tx")), "non-numeric subsong");
      CHECK(!decodeResumeState(rep("/a\t0", "/a\t4294967296")), "subsong above uint32");
      CHECK(!decodeResumeState(rep("/a\t0", "/a\\x\t0")), "bad escape");
      CHECK(!decodeResumeState(rep("cont\tNP", "cont\tNP\\")), "trailing lone backslash");
      CHECK(!decodeResumeState(rep("cont\tNP\n", "cont\tNP\nbogus\tx\n")), "unknown tag");
      CHECK(!decodeResumeState(rep("/a\t0\tNP\t1", "/a\t0\tNP")), "playing: too few fields");
      CHECK(!decodeResumeState(rep("/q\t0\t\t-", "/q\t0\t\t-\textra")), "queue: too many fields");
      CHECK(!decodeResumeState(ok + "queue\t/z\t0\t\t-\n"), "content after end");
      CHECK(!decodeResumeState(ok.substr(0, ok.find("queue\t") + 8)), "truncated mid record"); }
    { ResumeState s; s.hasPlaying = true; s.playing = T("/a"); s.queue = {T("/q")};
      for (double bad : {-1.0, std::nan("")}) {
          s.position = bad;
          auto d = decodeResumeState(encodeResumeState(s));
          CHECK(d && d->position == 0 && d->hasPlaying && d->queue.size() == 1, "invalid position clamps to 0"); } }
    CHECK(!decodeResumeState(""), "empty string");
    CHECK(!decodeResumeState("garbage"), "garbage");
    CHECK(!decodeResumeState("resume v2\nend\n"), "unknown version");

    g_context = "planResume";
    { ResumeSnapshot snap; snap.playlists = {P("Now Playing", 4, {{"/x",0},{"/y",0},{"/a.flac",0},{"/z",0}})};
      auto p = planResume(playingAt(2), snap);
      CHECK(p.start == ResumeStart::AtLocation, "at location");
      CHECK_EQ(p.startPlaylist, 4, "start playlist"); CHECK_EQ(p.startItem, 2, "start item");
      CHECK_EQ(p.continuePlaylist, 4, "continue in own playlist");
      CHECK_FLOAT_EQ(p.seekTo, 61.25, "seek");
      CHECK_EQ(p.queue.size(), 1, "one queued"); CHECK(p.queue[0].entry == 0 && !p.queue[0].byLocation, "orphan by handle"); }
    { ResumeSnapshot snap; snap.playlists = {P("Now Playing", 4, {{"/a.flac",0},{"/x",0},{"/y",0}})};
      CHECK_EQ(planResume(playingAt(2), snap).startItem, 0, "moved: found by scan"); }
    { ResumeSnapshot snap; snap.playlists = {P("Now Playing", 4, {{"/a.flac",0},{"/x",0},{"/a.flac",0}})};
      CHECK_EQ(planResume(playingAt(2), snap).startItem, 2, "duplicate: saved index wins"); }
    { ResumeState s = playingAt(0); s.playing = T("/img.flac", 3, "Now Playing", 0);
      ResumeSnapshot snap; snap.playlists = {P("Now Playing", 4, {{"/img.flac",1},{"/img.flac",2},{"/img.flac",3}})};
      CHECK_EQ(planResume(s, snap).startItem, 2, "cue subsong"); }
    { auto p = planResume(playingAt(2), ResumeSnapshot{});
      CHECK(p.start == ResumeStart::FromQueue, "playlist gone: from queue");
      CHECK_EQ(p.queue.size(), 2, "playing + queued");
      CHECK(p.queue[0].entry == kNoIndex && !p.queue[0].byLocation, "playing first, by handle");
      CHECK_EQ(p.queue[1].entry, 0, "then the queue");
      CHECK_EQ(p.continuePlaylist, kNoIndex, "no continuation"); }
    { ResumeState s = playingAt(2); s.continuation = "Albums";
      ResumeSnapshot snap; snap.playlists = {P("Now Playing", 4, {{"/x",0},{"/y",0},{"/a.flac",0}}), P("Albums", 1, {})};
      CHECK_EQ(planResume(s, snap).continuePlaylist, 1, "continuation elsewhere"); }
    { ResumeState s = playingAt(2); s.continuation = "Gone";
      ResumeSnapshot snap; snap.playlists = {P("Now Playing", 4, {{"/x",0},{"/y",0},{"/a.flac",0}})};
      CHECK_EQ(planResume(s, snap).continuePlaylist, 4, "continuation missing: own playlist"); }
    { ResumeState s = playingAt(2); s.queue = {T("/b.flac", 0, "Now Playing", 3), T("/c.flac", 0, "Now Playing", 1)};
      ResumeSnapshot snap; snap.playlists = {P("Now Playing", 4, {{"/x",0},{"/y",0},{"/a.flac",0},{"/b.flac",0}})};
      auto p = planResume(s, snap);
      CHECK(p.queue[0].byLocation && p.queue[0].playlist == 4 && p.queue[0].item == 3, "queued by location");
      CHECK(!p.queue[1].byLocation, "queued entry gone from playlist: by handle"); }
    { ResumeState s = playingAt(2); s.position = 0.4;
      ResumeSnapshot snap; snap.playlists = {P("Now Playing", 4, {{"/x",0},{"/y",0},{"/a.flac",0}})};
      CHECK_FLOAT_EQ(planResume(s, snap).seekTo, 0, "short position: no seek"); }
    { ResumeSnapshot snap; snap.playbackActive = true;
      auto p = planResume(playingAt(2), snap); CHECK(p.start == ResumeStart::None && p.queue.empty(), "already active"); }
    { ResumeSnapshot snap; snap.liveQueueCount = 1;
      auto p = planResume(playingAt(2), snap); CHECK(p.start == ResumeStart::None && p.queue.empty(), "live queue"); }
    { ResumeState s; s.queue = {T("/q1.flac"), T("/q2.flac")};
      auto p = planResume(s, ResumeSnapshot{});
      CHECK(p.start == ResumeStart::None && p.queue.size() == 2, "queue only: re-added, no start");
      CHECK_FLOAT_EQ(p.seekTo, 0, "queue only: no seek"); CHECK_EQ(p.continuePlaylist, kNoIndex, "queue only: no continuation"); }
    { auto p = planResume(ResumeState{}, ResumeSnapshot{}); CHECK(p.start == ResumeStart::None && p.queue.empty(), "empty"); }

    g_context = "referencedPlaylistNames";
    { ResumeState s = playingAt(2); s.continuation = "Albums"; s.queue = {T("/q", 0, "Now Playing", 1), T("/r"), T("/s", 0, "Mix", 0)};
      auto n = referencedPlaylistNames(s);
      CHECK(n == std::vector<std::string>({"Now Playing", "Albums", "Mix"}), "unique, first-seen order, no blanks"); }

    g_context = "resumeStateFromQueueManager";
    { auto s = resumeStateFromQueueManager("/a\n/b\n/c", 1, 6125, "Now Playing", 5, "Albums");
      CHECK(s && s->hasPlaying && s->playing.path == "/b" && s->playing.subsong == 0, "playing from index");
      CHECK(s->playing.playlist == "Now Playing" && s->playing.item == 5, "playing location");
      CHECK_FLOAT_EQ(s->position, 61.25, "centiseconds");
      CHECK(s->continuation == "Albums", "continuation");
      CHECK(s->queue.size() == 2 && s->queue[0].path == "/a" && s->queue[1].path == "/c", "rest is the queue, in order"); }
    { auto s = resumeStateFromQueueManager("/a\n\n/b", -1, 0, "", -1, "Albums");
      CHECK(s && !s->hasPlaying && s->queue.size() == 2 && s->continuation.empty(), "no playing; blank lines skipped"); }
    { auto s = resumeStateFromQueueManager("/a\n/b", 7, 100, "", -1, "");
      CHECK(s && !s->hasPlaying && s->queue.size() == 2, "index out of range: all queued"); }
    { auto s = resumeStateFromQueueManager("/a", 0, 100, "Now Playing", -1, "");
      CHECK(s && s->playing.item == kNoIndex, "item -1: no index"); }
    CHECK(!resumeStateFromQueueManager("", 0, 0, "", -1, ""), "empty paths: nothing");

    TEST_MAIN_END();
}
