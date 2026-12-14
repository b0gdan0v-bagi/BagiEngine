// Nested clips (BECore/Clips/ClipBinder, ClipPlayer): a sub-track plays another clip by config name inside the parent's time line, through the
// parent's sink, and CheckClip follows it.

#include <BECore/Animation/TweenManager.h>
#include <BECore/ClipEventLog.h>
#include <BECore/ClipMixFixture.h>
#include <BECore/Clips/ClipLibrary.h>
#include <BECore/Clips/ClipPlayer.h>
#include <BECore/Config/ConfigManager.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/Logger/LogEvent.h>
#include <Common/AllocCheck.h>
#include <Common/LogRecorder.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kSpeedPath = "component/ClipProbe/speed";

        /// A float track of @p path with keys `time:value` of @p keys, e.g. `{{0, 0}, {1, 8}}`
        String TrackXml(StringView path, std::initializer_list<Pair<float, float>> keys, StringView ease = "Linear") {
            String text = Format(R"(<track path="{}" kind="Float"><keys>)", path);
            for (const auto& [time, value] : keys) {
                text += Format(R"(<key time="{}" value="{}" ease="{}"/>)", time, value, ease);
            }
            return text + "</keys></track>";
        }

        String RampXml(float to, float seconds = 1.0f, StringView ease = "Linear") {
            return TrackXml(kSpeedPath, {{0.0f, 0.0f}, {seconds, to}}, ease);
        }

        String ClipXml(StringView attributes, StringView tracks, StringView events = {}, StringView subTracks = {}) {
            return Format("<Clip {}><tracks>{}</tracks><events>{}</events><subTracks>{}</subTracks></Clip>", attributes, tracks, events, subTracks);
        }

        String EventXml(StringView name, float time) {
            return Format(R"(<event name="{}" time="{}"/>)", name, time);
        }

        String SubXml(StringView clip, float start = 0.0f, float speed = 1.0f) {
            return Format(R"(<subTrack clip="{}" start="{}" speed="{}"/>)", clip, start, speed);
        }

    }  // namespace

    class ClipNestedTest : public ClipMixFixture {
    protected:
        void SetUp() override {
            ClipMixFixture::SetUp();
            _folder = TestTempDirectory("clip_nested");
            MakeEmptyDirectory(_folder);
        }

        void TearDown() override {
            _configs.reset();
            RemoveDirectory(_folder);
            ClipMixFixture::TearDown();
        }

        /// The clip configs of the case, by name; a config manager of their own reads them
        void Provide(const Vector<Pair<String, String>>& clips) {
            for (const auto& [name, text] : clips) {
                WriteFile(_folder / Format("{}.xml", name), text);
            }
            ASSERT_TRUE(_fileSystem.Mount(MountPoints::config, _folder));
            _configs = MakeUnique<ConfigManager>(_fileSystem);
            _configs->Initialize();
        }

        static AnimationClip ParentOf(std::initializer_list<ClipSubTrack> subTracks) {
            AnimationClip clip;
            clip.subTracks = Vector<ClipSubTrack>(subTracks);
            return clip;
        }

        ClipPlayOptions Options() const {
            return {.name = "Parent", .configs = _configs.get()};
        }

        IntrusivePtr<TweenHandle> Play(const AnimationClip& clip, ClipBindReport* report = nullptr) {
            return PlayClip(_tweens, *_node, clip, Options(), report);
        }

        IntrusivePtr<ClipLayer> Layer(const AnimationClip& clip, float weight) {
            return _mixer->Play(_tweens, *_node, clip, Options(), weight);
        }

        /// The speed of the probe after each of @p count frames
        Vector<float> Speeds(int count) {
            Vector<float> speeds;
            for (int frame = 0; frame < count; ++frame) {
                Frames(1);
                speeds.push_back(Probe()._speed);
            }
            return speeds;
        }

        Path _folder;
        FileSystem _fileSystem;
        UniquePtr<ConfigManager> _configs;
        EventLog _log;
    };

    TEST_F(ClipNestedTest, ANestedClipWritesFromItsStartAndNothingBefore) {
        Provide({{"Child", ClipXml("", TrackXml(kSpeedPath, {{0.0f, 4.0f}, {1.0f, 12.0f}}))}});
        const auto handle = Play(ParentOf({SubTrack("Child", 0.5f)}));
        EXPECT_EQ(Speeds(1)[0], 0.0f) << "0.25 seconds in: not started";
        EXPECT_EQ(Speeds(1)[0], 4.0f) << "0.5: the first key is written when the clip starts";
        EXPECT_EQ(Speeds(1)[0], 6.0f);
        Frames(2);
        EXPECT_FALSE(handle->IsFinished()) << "1.25 of 1.5";
        Frames(1);
        EXPECT_EQ(Probe()._speed, 12.0f);
        EXPECT_TRUE(handle->IsFinished()) << "the parent is as long as the nested clip's end";
    }

    TEST_F(ClipNestedTest, TheSpeedOfASubTrackScalesTheNestedRun) {
        Provide({{"Child", ClipXml("", RampXml(8.0f))}});
        {
            const auto fast = Play(ParentOf({SubTrack("Child", 0.0f, 2.0f)}));
            EXPECT_EQ(Speeds(1)[0], 4.0f) << "a quarter second is half a second of the clip";
            Frames(1);
            EXPECT_EQ(Probe()._speed, 8.0f);
            EXPECT_TRUE(fast->IsFinished());
        }
        const auto slow = Play(ParentOf({SubTrack("Child", 0.0f, 0.5f)}));
        EXPECT_EQ(Speeds(1)[0], 1.0f);
        Frames(6);
        EXPECT_FALSE(slow->IsFinished());
        Frames(1);
        EXPECT_TRUE(slow->IsFinished());
        EXPECT_EQ(Probe()._speed, 8.0f);
    }

    TEST_F(ClipNestedTest, TheParentIsAsLongAsTheLatestEndOfItsOwnTracksAndItsNestedClips) {
        Provide({{"Child", ClipXml("", RampXml(8.0f))}});
        AnimationClip parent = ParentOf({SubTrack("Child", 0.0f)});
        parent.tracks = {FloatTrack("component/ClipProbe/bounded", {Key(0.0f, 0.0f), Key(2.0f, 4.0f)})};
        const auto handle = Play(parent);
        Frames(7);
        EXPECT_FALSE(handle->IsFinished()) << "the nested clip ended at 1, the parent's own track at 2";
        Frames(1);
        EXPECT_TRUE(handle->IsFinished());
    }

    TEST_F(ClipNestedTest, ASeekIntoTheNestedStretchWritesItsEasedValueAndFiresNoEvent) {
        Provide({{"Child", ClipXml("", RampXml(8.0f, 1.0f, "QuadIn"), EventXml("Early", 0.25f) + EventXml("Late", 0.75f))}});
        const auto handle = Play(ParentOf({SubTrack("Child", 0.5f)}));
        ASSERT_TRUE(handle->Seek(1.0f));
        EXPECT_EQ(Probe()._speed, 2.0f) << "half of the nested run, QuadIn: a quarter of 8";
        EXPECT_TRUE(_log.heard.empty());
        Frames(2);
        EXPECT_EQ(_log.Count("Early"_intern), 0U) << "it counts as fired by the seek";
        EXPECT_EQ(_log.Count("Late"_intern), 1U);
    }

    TEST_F(ClipNestedTest, ANestedEventCarriesTheNameOfTheClipItIsIn) {
        Provide({{"Child", ClipXml("", RampXml(8.0f), EventXml("Ping", 0.5f))}});
        AnimationClip parent = ParentOf({SubTrack("Child", 0.5f, 2.0f)});
        parent.events = {EventKey("Pong", 0.25f)};
        ClipBindReport report;
        const auto handle = Play(parent, &report);
        EXPECT_EQ(report.events, 2U);
        EXPECT_EQ(report.nested, 1U);
        Frames(2);
        ASSERT_EQ(_log.heard.size(), 1U);
        EXPECT_EQ(_log.heard[0].name, "Pong"_intern);
        EXPECT_EQ(_log.heard[0].clip, "Parent"_intern);
        EXPECT_EQ(_log.Count("Ping"_intern), 0U) << "at 0.5 + 0.5 / 2 = 0.75";
        Frames(2);
        ASSERT_EQ(_log.heard.size(), 2U);
        EXPECT_EQ(_log.heard[1].name, "Ping"_intern);
        EXPECT_EQ(_log.heard[1].clip, "Child"_intern);
        EXPECT_EQ(_log.heard[1].node, "A"_intern);
    }

    TEST_F(ClipNestedTest, ANestedClipOfALayerIsBlendedAtTheWeightOfThatLayer) {
        Provide({{"Child", ClipXml("", RampXml(8.0f))}, {"Steady", ClipXml("", TrackXml(kSpeedPath, {{0.0f, 8.0f}, {1.0f, 8.0f}}))}});
        const auto other = Layer(*ReadClipConfig(*_configs, "Steady"), 0.5f);
        const auto parent = Layer(ParentOf({SubTrack("Child")}), 0.5f);
        ASSERT_TRUE(other);
        ASSERT_TRUE(parent);
        Frames(2);
        EXPECT_EQ(Probe()._speed, 6.0f) << "the mean of the nested 4 and the other layer's 8";
        ASSERT_TRUE(_mixer->SetWeight(*parent, 0.0f));
        EXPECT_EQ(Probe()._speed, 8.0f) << "a parent at weight 0 writes nothing, nested clips included";
        Frames(1);
        EXPECT_EQ(Probe()._speed, 8.0f);
    }

    TEST_F(ClipNestedTest, ALayerAtWeightZeroFiresNoNestedEventUntilItHasWeight) {
        Provide({{"Child", ClipXml("", RampXml(8.0f), EventXml("Early", 0.25f) + EventXml("Late", 0.75f))}});
        const auto parent = Layer(ParentOf({SubTrack("Child")}), 0.0f);
        ASSERT_TRUE(parent);
        Frames(1);
        EXPECT_TRUE(_log.heard.empty());
        EXPECT_EQ(Probe()._speed, 0.0f);
        ASSERT_TRUE(_mixer->SetWeight(*parent, 0.5f));
        Frames(2);
        ASSERT_EQ(_log.heard.size(), 1U);
        EXPECT_EQ(_log.heard[0].name, "Late"_intern);
    }

    TEST_F(ClipNestedTest, AClipThatCannotBeReadIsOneErrorAndTheRestPlays) {
        Provide({{"Child", ClipXml("", RampXml(8.0f))}, {"Broken", "<Clip><nonsense/></Clip>"}});
        AnimationClip parent = ParentOf({SubTrack("Missing"), SubTrack("Broken"), SubTrack("Child")});
        const LogRecorder log;
        ClipBindReport report;
        const auto handle = Play(parent, &report);
        LogEvent::Flush();
        EXPECT_EQ(report.subSkipped, 2U);
        EXPECT_EQ(report.nested, 1U);
        EXPECT_EQ(log.Count(LogLevel::Error, {"Clip 'Parent': sub-track 0 ('Missing')"}), 1U);
        EXPECT_EQ(log.Count(LogLevel::Error, {"Clip 'Parent': sub-track 1 ('Broken')"}), 1U);
        EXPECT_EQ(log.Count(LogLevel::Error, {"Clip 'Parent'"}), 2U);
        Frames(2);
        EXPECT_EQ(Probe()._speed, 4.0f) << "the clip that reads plays";
    }

    TEST_F(ClipNestedTest, ATrackOfANestedClipThatDoesNotResolveNamesTheNestedClip) {
        Provide({{"Child", ClipXml("", TrackXml("child/ghost/component/ClipProbe/speed", {{0.0f, 0.0f}, {1.0f, 8.0f}}) + RampXml(8.0f))}});
        const LogRecorder log;
        ClipBindReport report;
        const auto handle = Play(ParentOf({SubTrack("Child")}), &report);
        LogEvent::Flush();
        EXPECT_EQ(report.resolved, 1U);
        EXPECT_EQ(report.skipped, 1U);
        EXPECT_EQ(log.Count(LogLevel::Error, {"Clip 'Child': track 0", "there is no child 'ghost'"}), 1U);
    }

    TEST_F(ClipNestedTest, AClipThatNamesItselfStopsAtTheDepthLimitWithOneError) {
        Provide({{"Loop", ClipXml("", RampXml(8.0f), {}, SubXml("Loop", 0.5f))}});
        const LogRecorder log;
        ClipBindReport report;
        const auto handle = Play(ParentOf({SubTrack("Loop")}), &report);
        LogEvent::Flush();
        EXPECT_EQ(report.nested, ClipLimits::kMaxNestingDepth);
        EXPECT_EQ(report.subSkipped, 1U);
        EXPECT_EQ(log.Count(LogLevel::Error, {"Clip 'Loop': sub-track 0 ('Loop')", "nested deeper than"}), 1U);
        EXPECT_EQ(log.Count(LogLevel::Error, {"Clip"}), 1U);
        Frames(24);
        EXPECT_TRUE(handle->IsFinished());
    }

    TEST_F(ClipNestedTest, AFanOutPastTheCountLimitIsCutAndEachRefusedSubTrackIsOneError) {
        Provide({{"Leaf", ClipXml("", RampXml(8.0f))}, {"Mid", ClipXml("", {}, {}, SubXml("Leaf") + SubXml("Leaf"))}});
        AnimationClip parent;
        for (size_t i = 0; i < ClipLimits::kMaxSubTracks; ++i) {
            parent.subTracks.push_back(SubTrack("Mid"));
        }
        const LogRecorder log;
        ClipBindReport report;
        const auto handle = Play(parent, &report);
        LogEvent::Flush();
        EXPECT_EQ(report.nested, ClipLimits::kMaxNestedPerPlay);
        EXPECT_GT(report.subSkipped, 0U);
        EXPECT_EQ(log.Count(LogLevel::Error, {"a play holds at most 64 nested clips"}), report.subSkipped);
        EXPECT_EQ(log.Count(LogLevel::Error, {"Clip"}), report.subSkipped);
    }

    TEST_F(ClipNestedTest, ANestedClipWithRepeatAndYoyoRunsInsideAYoyoParentAndBackwardsWithIt) {
        Provide({{"Child", ClipXml(R"(repeat="2" yoyo="true")", RampXml(8.0f))}});
        AnimationClip parent = ParentOf({SubTrack("Child", 0.5f)});
        parent.repeat = 2;
        parent.yoyo = true;
        const auto handle = Play(parent);
        // The nested run is 2 seconds long from 0.5: up, then down. The parent's backward leg replays it reversed from 2.5 on
        const Vector<float> expected = {0.0f, 0.0f, 2.0f, 4.0f, 6.0f, 8.0f, 6.0f, 4.0f, 2.0f, 0.0f, 2.0f, 4.0f, 6.0f, 8.0f, 6.0f, 4.0f, 2.0f, 0.0f};
        const Vector<float> speeds = Speeds(static_cast<int>(expected.size()));
        EXPECT_EQ(speeds, expected);
        EXPECT_FALSE(handle->IsFinished()) << "4.5 of 5 seconds: 2.5 forward and 2.5 back";
        Frames(2);
        EXPECT_TRUE(handle->IsFinished());
    }

    TEST_F(ClipNestedTest, TheGamesConfigsAreReadWhenNoneIsGiven) {
        Provide({{"Child", ClipXml("", RampXml(8.0f))}});
        UniquePtr<ConfigManager> original = EngineEnvironment::UseConfigManager(std::move(_configs));
        const auto handle = PlayClip(_tweens, *_node, ParentOf({SubTrack("Child")}), {.name = "Parent"});
        _configs = EngineEnvironment::UseConfigManager(std::move(original));
        Frames(2);
        EXPECT_EQ(Probe()._speed, 4.0f);
    }

    TEST_F(ClipNestedTest, NoAllocationWhileANestedClipPlays) {
        Provide({{"Child", ClipXml("", RampXml(8.0f, 2.0f), EventXml("Ping", 0.75f))}});
        const auto plain = Play(ParentOf({SubTrack("Child", 0.25f, 2.0f)}));
        const auto layer = Layer(ParentOf({SubTrack("Child", 0.25f, 2.0f)}), 1.0f);
        _log.heard.reserve(8);
        Frames(2);
        ExpectNoAllocations([&] { Frames(1); });
        EXPECT_EQ(_log.heard.size(), 2U);
    }

    TEST_F(ClipNestedTest, CheckClipFollowsNestedClipsAndNamesTheClipOfAFault) {
        Provide(
            {{"Child", ClipXml("", TrackXml("child/ghost/component/ClipProbe/speed", {{0.0f, 0.0f}, {1.0f, 8.0f}}) + RampXml(8.0f), {}, SubXml("Missing"))}, {"Clean", ClipXml("", RampXml(8.0f))}});
        AnimationClip parent = ParentOf({SubTrack("Child"), SubTrack("Clean"), SubTrack("Absent")});
        parent.tracks = {FloatTrack("component/ClipProbe/ghost", {Key(0.0f, 0.0f), Key(1.0f, 1.0f)})};

        const Vector<ClipTrackFault> faults = CheckClip(*_node, parent, _configs.get());
        ASSERT_EQ(faults.size(), 4U);
        EXPECT_EQ(faults[0].clip, "");
        EXPECT_EQ(faults[0].track, 0U);
        EXPECT_EQ(faults[0].subTrack, ClipTrackFault::kNone);
        EXPECT_EQ(faults[1].clip, "Child");
        EXPECT_EQ(faults[1].track, 0U);
        EXPECT_EQ(faults[1].path, "child/ghost/component/ClipProbe/speed");
        EXPECT_NE(faults[1].reason.find("there is no child 'ghost'"), String::npos) << faults[1].reason.c_str();
        EXPECT_EQ(faults[2].clip, "Child");
        EXPECT_EQ(faults[2].track, ClipTrackFault::kNone);
        EXPECT_EQ(faults[2].subTrack, 0U);
        EXPECT_EQ(faults[2].path, "Missing");
        EXPECT_EQ(faults[3].clip, "");
        EXPECT_EQ(faults[3].subTrack, 2U);
        EXPECT_EQ(faults[3].path, "Absent");

        const LogRecorder log;
        ClipBindReport report;
        const auto handle = Play(parent, &report);
        LogEvent::Flush();
        EXPECT_EQ(report.skipped + report.subSkipped, faults.size()) << "what the check reports is what the play skips";
        EXPECT_EQ(log.Count(LogLevel::Error, {"Clip"}), faults.size());
    }

    TEST_F(ClipNestedTest, CheckClipOfAClipThatNamesItselfSaysDepthOnceAndOfACleanOneNothing) {
        Provide({{"Loop", ClipXml("", RampXml(8.0f), {}, SubXml("Loop"))}, {"Clean", ClipXml("", RampXml(8.0f))}});
        const Vector<ClipTrackFault> faults = CheckClip(*_node, ParentOf({SubTrack("Loop")}), _configs.get());
        ASSERT_EQ(faults.size(), 1U);
        EXPECT_EQ(faults[0].clip, "Loop");
        EXPECT_EQ(faults[0].subTrack, 0U);
        EXPECT_NE(faults[0].reason.find("nested deeper than"), String::npos) << faults[0].reason.c_str();
        EXPECT_TRUE(CheckClip(*_node, ParentOf({SubTrack("Clean")}), _configs.get()).empty());
    }

    TEST_F(ClipNestedTest, ASpeedOutOfBoundsOfAClipBuiltInCodeIsRefused) {
        Provide({{"Child", ClipXml("", RampXml(8.0f))}});
        AnimationClip parent = ParentOf({SubTrack("Child", 0.0f, 0.0f)});
        const Vector<ClipTrackFault> faults = CheckClip(*_node, parent, _configs.get());
        ASSERT_EQ(faults.size(), 1U);
        EXPECT_NE(faults[0].reason.find("speed"), String::npos) << faults[0].reason.c_str();
        ClipBindReport report;
        const LogRecorder log;
        const auto handle = Play(parent, &report);
        EXPECT_EQ(report.subSkipped, 1U);
    }

}  // namespace BECore::Tests
