// An animation clip file read into `AnimationClip` (BECore/Clips): what each form reads to, the cooked form, sanitizing, and every refusal with the name it says.

#include <BECore/ClipTestHelpers.h>
#include <BECore/Clips/AnimationClip.h>
#include <BECore/Clips/ClipLibrary.h>
#include <BECore/Config/ConfigManager.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Particles/ParticleEffect.h>
#include <BECore/Reflection/BinarySerializer.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Text/Utf8.h>
#include <Common/ContentBinaryFiles.h>
#include <Common/EngineEnvironment.h>
#include <Common/LogRecorder.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <cmath>
#include <gtest/gtest.h>
#include <limits>

namespace BECore::Tests {

    namespace {

        constexpr const char* kClipsDoc = "src/Modules/BECore/Clips/CLAUDE.md";

        // The example clip of Clips/CLAUDE.md: the doc quotes this text, and a test below checks that it still does
        constexpr const char* kExampleClip = R"(<Clip repeat="2" yoyo="true" frameClass="Interactive">
  <tracks>
    <track path="component/TransformComponent/x" kind="Float">
      <keys>
        <key time="0" value="0"/>
        <key time="0.5" ease="QuadOut" value="120"/>
        <key time="1" value="40"/>
      </keys>
    </track>
    <track path="child/Label/component/SpriteRendererComponent/flipX" kind="Bool">
      <keys>
        <key time="0" on="false"/>
        <key time="0.5" on="true"/>
      </keys>
    </track>
    <track path="component/QuadRendererComponent/color" kind="Color">
      <keys>
        <key time="0"><color r="255" g="0" b="0" a="255"/></key>
        <key time="1" ease="SineInOut"><color r="0" g="0" b="255" a="128"/></key>
      </keys>
    </track>
    <track path="component/TransformComponent/scaleX" kind="Float">
      <keys>
        <key time="0" value="1"/>
        <key time="0.25" value="2"/>
      </keys>
    </track>
  </tracks>
  <events>
    <event name="Hit" time="0.5" value="3"/>
  </events>
  <subTracks>
    <subTrack kind="Clip" clip="Sparkle" start="0.25" speed="2"/>
    <subTrack kind="Particle" target="child/Sparks" start="0.5" length="1"/>
    <subTrack kind="Sound" target="assets/sounds/Blip.wav" start="0.25" volume="0.8"/>
  </subTracks>
</Clip>)";

        constexpr StringView kName = "ClipLoadTestClip";

        bool Says(const String& problem, StringView words) {
            return StringView(problem).find(words) != StringView::npos;
        }

        String Lines(const Vector<String>& problems) {
            String text;
            for (const String& problem : problems) {
                text += problem;
                text += '\n';
            }
            return text;
        }

        ClipKey KeyAt(float time) {
            ClipKey key;
            key.time = time;
            return key;
        }

        ClipTrack TrackOf(StringView path, std::initializer_list<float> times) {
            ClipTrack track;
            track.path = String(path);
            for (const float time : times) {
                track.keys.push_back(KeyAt(time));
            }
            return track;
        }

        Vector<uint8_t> BytesOf(const AnimationClip& clip) {
            BinarySerializer writer;
            clip.Serialize(writer);
            return writer.GetData();
        }

    }  // namespace

    /// A manager over a folder of a temporary directory, so a clip is a file of `config/` as a game has it
    class AnimationClipLoadTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            _folder = TestTempDirectory("clip_load");
            MakeEmptyDirectory(_folder);
        }

        void TearDown() override {
            RemoveDirectory(_folder);
        }

        std::expected<AnimationClip, Vector<String>> LoadXml(StringView xml, StringView name = kName) {
            WriteFile(_folder / Format("{}.xml", name), xml);
            return Load(name);
        }

        std::expected<AnimationClip, Vector<String>> LoadBin(const Vector<uint8_t>& bytes, StringView name = kName) {
            WriteContentBytes(_folder / Format("{}.bin", name), bytes);
            return Load(name);
        }

        std::expected<AnimationClip, Vector<String>> Load(StringView name) {
            EXPECT_TRUE(_fileSystem.Mount(MountPoints::config, _folder));
            ConfigManager manager(_fileSystem);
            manager.Initialize();
            return LoadClip(manager, name);
        }

        std::expected<AnimationClip, Vector<String>> ReadQuietly(StringView name) {
            EXPECT_TRUE(_fileSystem.Mount(MountPoints::config, _folder));
            ConfigManager manager(_fileSystem);
            manager.Initialize();
            return ReadClipConfig(manager, name);
        }

        /// The problems of a read of @p xml: one for each cause, each naming the clip
        Vector<String> RefusalOf(StringView xml) {
            const auto loaded = LoadXml(xml);
            EXPECT_FALSE(loaded.has_value()) << String(xml).c_str();
            if (loaded.has_value()) {
                return {};
            }
            for (const String& problem : loaded.error()) {
                EXPECT_TRUE(Says(problem, "Clip 'ClipLoadTestClip': ")) << problem.c_str();
            }
            return loaded.error();
        }

        Path _folder;
        FileSystem _fileSystem;
    };

    TEST_F(AnimationClipLoadTest, EveryKindOfTrackReadsToItsKeys) {
        const auto loaded = LoadXml(kExampleClip);
        ASSERT_TRUE(loaded.has_value()) << Lines(loaded.error()).c_str();
        const AnimationClip& clip = *loaded;
        EXPECT_EQ(clip.repeat, 2);
        EXPECT_TRUE(clip.yoyo);
        EXPECT_FALSE(clip.loop);
        ASSERT_TRUE(clip.frameClass.has_value());
        EXPECT_EQ(*clip.frameClass, AnimationFrameClass::Interactive);
        ASSERT_EQ(clip.tracks.size(), 4U);

        const ClipTrack& position = clip.tracks[0];
        EXPECT_EQ(position.path, "component/TransformComponent/x");
        EXPECT_EQ(position.kind, ClipTrackKind::Float);
        ASSERT_EQ(position.keys.size(), 3U);
        EXPECT_EQ(position.keys[1].time, 0.5f);
        EXPECT_EQ(position.keys[1].ease, EaseType::QuadOut);
        EXPECT_EQ(position.keys[1].value, 120.0f);
        EXPECT_EQ(position.keys[0].ease, EaseType::Linear);

        const ClipTrack& flag = clip.tracks[1];
        EXPECT_EQ(flag.kind, ClipTrackKind::Bool);
        ASSERT_EQ(flag.keys.size(), 2U);
        EXPECT_FALSE(flag.keys[0].on);
        EXPECT_TRUE(flag.keys[1].on);

        const ClipTrack& tint = clip.tracks[2];
        EXPECT_EQ(tint.kind, ClipTrackKind::Color);
        ASSERT_EQ(tint.keys.size(), 2U);
        EXPECT_EQ(tint.keys[0].color.g, 0);
        EXPECT_EQ(tint.keys[1].color.b, 255);
        EXPECT_EQ(tint.keys[1].color.a, 128);
        EXPECT_EQ(tint.keys[1].ease, EaseType::SineInOut);

        EXPECT_FLOAT_EQ(clip.Duration(), 1.5f);
    }

    TEST_F(AnimationClipLoadTest, AVec2TrackReadsBothNumbersAndAnUnsetFrameClassStaysUnset) {
        const auto loaded = LoadXml(R"(<Clip loop="true"><tracks>
            <track path="component/T/pos" kind="Vec2"><keys><key time="2" value="3" valueY="4"/></keys></track>
        </tracks></Clip>)");
        ASSERT_TRUE(loaded.has_value()) << Lines(loaded.error()).c_str();
        EXPECT_TRUE(loaded->loop);
        EXPECT_FALSE(loaded->frameClass.has_value());
        ASSERT_EQ(loaded->tracks.size(), 1U);
        EXPECT_EQ(loaded->tracks[0].kind, ClipTrackKind::Vec2);
        EXPECT_EQ(loaded->tracks[0].keys[0].value, 3.0f);
        EXPECT_EQ(loaded->tracks[0].keys[0].valueY, 4.0f);
    }

    TEST_F(AnimationClipLoadTest, ARotationTrackReadsItsThreeAngles) {
        const auto loaded = LoadXml(R"(<Clip><tracks>
            <track path="component/T/turn" kind="Rotation"><keys><key time="2" value="3" valueY="4" valueZ="370"/></keys></track>
        </tracks></Clip>)");
        ASSERT_TRUE(loaded.has_value()) << Lines(loaded.error()).c_str();
        ASSERT_EQ(loaded->tracks.size(), 1U);
        EXPECT_EQ(loaded->tracks[0].kind, ClipTrackKind::Rotation);
        EXPECT_EQ(loaded->tracks[0].keys[0].value, 3.0f);
        EXPECT_EQ(loaded->tracks[0].keys[0].valueY, 4.0f);
        EXPECT_EQ(loaded->tracks[0].keys[0].valueZ, 370.0f) << "an angle is kept as written, not brought into a turn";
    }

    TEST_F(AnimationClipLoadTest, ACookedClipLoadsEqualToItsXml) {
        const auto fromXml = LoadXml(kExampleClip);
        ASSERT_TRUE(fromXml.has_value()) << Lines(fromXml.error()).c_str();

        const auto fromBin = LoadBin(StampedContentBytes(AnimationClip::GetStaticTypeName(), *fromXml), "ClipLoadTestCooked");
        ASSERT_TRUE(fromBin.has_value()) << Lines(fromBin.error()).c_str();
        EXPECT_EQ(BytesOf(*fromBin), BytesOf(*fromXml));
    }

    TEST_F(AnimationClipLoadTest, SanitizingMakesAnyValuesSafe) {
        constexpr float kNaN = std::numeric_limits<float>::quiet_NaN();
        AnimationClip clip;
        clip.repeat = -4;
        ClipTrack unsorted = TrackOf("a", {0.5f, 0.0f, 0.25f, 0.25f});
        unsorted.keys[2].value = 1.0f;  // the two keys at 0.25 stay in their order: a step
        unsorted.keys[3].value = 2.0f;
        clip.tracks.push_back(unsorted);
        ClipTrack broken = TrackOf("b", {kNaN, -1.0f, 1.0e9f});
        broken.keys[0].value = kNaN;
        broken.keys[1].valueY = std::numeric_limits<float>::infinity();
        broken.keys[2].valueZ = kNaN;
        clip.tracks.push_back(broken);
        clip.tracks.push_back(TrackOf("empty", {}));
        clip.tracks.push_back(TrackOf(String(ClipLimits::kMaxPathBytes + 1, 'x'), {0.0f}));

        const AnimationClip safe = clip.Sanitized();
        EXPECT_EQ(clip.tracks.size(), 4U) << "Sanitized leaves the original alone";
        EXPECT_EQ(safe.repeat, 1);
        ASSERT_EQ(safe.tracks.size(), 2U) << "a track with no key and one with a path past the limit are dropped";
        const Vector<ClipKey>& keys = safe.tracks[0].keys;
        ASSERT_EQ(keys.size(), 4U);
        EXPECT_EQ(keys[0].time, 0.0f);
        EXPECT_EQ(keys[1].time, 0.25f);
        EXPECT_EQ(keys[1].value, 1.0f);
        EXPECT_EQ(keys[2].value, 2.0f);
        EXPECT_EQ(keys[3].time, 0.5f);

        for (const ClipKey& key : safe.tracks[1].keys) {
            EXPECT_TRUE(std::isfinite(key.time) && std::isfinite(key.value) && std::isfinite(key.valueY) && std::isfinite(key.valueZ));
            EXPECT_GE(key.time, 0.0f);
            EXPECT_LE(key.time, ClipLimits::kMaxTime);
        }
    }

    TEST_F(AnimationClipLoadTest, SanitizingCutsTracksAndKeysBeyondTheLimits) {
        AnimationClip clip;
        for (size_t i = 0; i < ClipLimits::kMaxTracks + 3; ++i) {
            clip.tracks.push_back(TrackOf("p", {0.0f}));
        }
        clip.tracks[0].keys.resize(ClipLimits::kMaxKeysPerTrack + 5);
        const AnimationClip safe = clip.Sanitized();
        EXPECT_EQ(safe.tracks.size(), ClipLimits::kMaxTracks);
        EXPECT_EQ(safe.tracks[0].keys.size(), ClipLimits::kMaxKeysPerTrack);
    }

    TEST_F(AnimationClipLoadTest, EventsAndSubTracksReadFromXmlAndFromACookedConfig) {
        const auto loaded = LoadXml(kExampleClip);
        ASSERT_TRUE(loaded.has_value()) << Lines(loaded.error()).c_str();
        ASSERT_EQ(loaded->events.size(), 1U);
        EXPECT_EQ(loaded->events[0].name, "Hit");
        EXPECT_EQ(loaded->events[0].time, 0.5f);
        EXPECT_EQ(loaded->events[0].value, 3.0f);
        ASSERT_EQ(loaded->subTracks.size(), 3U);
        EXPECT_EQ(loaded->subTracks[0].kind, ClipSubTrackKind::Clip);
        EXPECT_EQ(loaded->subTracks[0].clip, "Sparkle");
        EXPECT_EQ(loaded->subTracks[0].start, 0.25f);
        EXPECT_EQ(loaded->subTracks[0].speed, 2.0f);
        EXPECT_EQ(loaded->subTracks[1].kind, ClipSubTrackKind::Particle);
        EXPECT_EQ(loaded->subTracks[1].target, "child/Sparks");
        EXPECT_EQ(loaded->subTracks[1].start, 0.5f);
        EXPECT_EQ(loaded->subTracks[1].length, 1.0f);
        EXPECT_EQ(loaded->subTracks[2].kind, ClipSubTrackKind::Sound);
        EXPECT_EQ(loaded->subTracks[2].target, "assets/sounds/Blip.wav");
        EXPECT_EQ(loaded->subTracks[2].volume, 0.8f);

        const auto cooked = LoadBin(StampedContentBytes(AnimationClip::GetStaticTypeName(), *loaded), "ClipLoadTestCookedEvents");
        ASSERT_TRUE(cooked.has_value()) << Lines(cooked.error()).c_str();
        EXPECT_EQ(BytesOf(*cooked), BytesOf(*loaded));
        EXPECT_EQ(At(cooked->events, 0).name, "Hit");
        EXPECT_EQ(At(cooked->subTracks, 0).clip, "Sparkle");
        EXPECT_EQ(At(cooked->subTracks, 1).kind, ClipSubTrackKind::Particle);
        EXPECT_EQ(At(cooked->subTracks, 2).target, "assets/sounds/Blip.wav");
    }

    TEST_F(AnimationClipLoadTest, TheKindsOfASubTrackKeepTheirNumbersInACookedClip) {
        EXPECT_EQ(static_cast<uint8_t>(ClipSubTrackKind::Clip), 0);
        EXPECT_EQ(static_cast<uint8_t>(ClipSubTrackKind::Particle), 1);
        EXPECT_EQ(static_cast<uint8_t>(ClipSubTrackKind::Sound), 2);
    }

    TEST_F(AnimationClipLoadTest, AParticleAndASoundSubTrackTakeTheirDefaultsAndTheRootAsATarget) {
        const auto loaded = LoadXml(R"(<Clip><subTracks><subTrack kind="Particle" length="2"/><subTrack kind="Sound" target="a.wav"/></subTracks></Clip>)");
        ASSERT_TRUE(loaded.has_value()) << Lines(loaded.error()).c_str();
        ASSERT_EQ(loaded->subTracks.size(), 2U);
        EXPECT_TRUE(loaded->subTracks[0].target.empty()) << "an empty target is the root";
        EXPECT_EQ(loaded->subTracks[1].volume, 1.0f);
    }

    TEST_F(AnimationClipLoadTest, TheListWrappersTakeChildrenOfAnyNameAndAMissingSpeedIsOne) {
        const auto loaded = LoadXml(R"(<Clip><events><item name="A" time="1"/><item name="B" time="0"/></events><subTracks><item clip="Other"/></subTracks></Clip>)");
        ASSERT_TRUE(loaded.has_value()) << Lines(loaded.error()).c_str();
        ASSERT_EQ(loaded->events.size(), 2U);
        EXPECT_EQ(loaded->events[0].name, "B") << "sorted by time";
        ASSERT_EQ(loaded->subTracks.size(), 1U);
        EXPECT_EQ(loaded->subTracks[0].speed, 1.0f);
        EXPECT_EQ(loaded->subTracks[0].start, 0.0f);
    }

    TEST_F(AnimationClipLoadTest, AClipWithNeitherEventsNorSubTracksIsAsItWas) {
        const auto loaded = LoadXml(R"(<Clip repeat="3"><tracks><track path="a" kind="Float"><keys><key time="2"/></keys></track></tracks></Clip>)");
        ASSERT_TRUE(loaded.has_value()) << Lines(loaded.error()).c_str();
        EXPECT_TRUE(loaded->events.empty());
        EXPECT_TRUE(loaded->subTracks.empty());
        EXPECT_FLOAT_EQ(loaded->Duration(), 2.0f);
    }

    TEST_F(AnimationClipLoadTest, SanitizingSortsAndClampsEventsAndSubTracks) {
        constexpr float kNaN = std::numeric_limits<float>::quiet_NaN();
        AnimationClip clip;
        clip.events = {EventKey("late", 3.0f),
                       EventKey("nan", kNaN, 5.0f),
                       EventKey("first", 1.0f, 1.0f),
                       EventKey("second", 1.0f, 2.0f),
                       EventKey("far", 1.0e9f, 1.0e9f),
                       EventKey("", 0.0f),
                       EventKey(String(ClipLimits::kMaxEventNameBytes + 1, 'n'), 0.0f)};
        clip.subTracks = {SubTrack("Slow", 1.0f, 0.0f),
                          SubTrack("Nan", kNaN, kNaN),
                          SubTrack("Fast", 2.0f, 1000.0f),
                          SubTrack("Ok", 1.0e9f, 0.5f),
                          SubTrack(""),
                          SubTrack(String(ClipLimits::kMaxClipNameBytes + 1, 'c'))};
        clip.subTracks[0].kind = static_cast<ClipSubTrackKind>(200);

        const AnimationClip safe = clip.Sanitized();
        EXPECT_EQ(clip.events.size(), 7U) << "Sanitized leaves the original alone";
        ASSERT_EQ(safe.events.size(), 5U) << "an event with no name and one with a name past the limit are dropped";
        EXPECT_EQ(safe.events[0].name, "nan");
        EXPECT_EQ(safe.events[0].time, 0.0f);
        EXPECT_EQ(safe.events[1].name, "first");
        EXPECT_EQ(safe.events[2].name, "second") << "equal times keep their order";
        EXPECT_EQ(safe.events[3].name, "late");
        EXPECT_EQ(safe.events[4].time, ClipLimits::kMaxTime);
        EXPECT_EQ(safe.events[4].value, ClipLimits::kMaxValue);

        ASSERT_EQ(safe.subTracks.size(), 4U);
        EXPECT_EQ(safe.subTracks[0].speed, 1.0f);
        EXPECT_EQ(safe.subTracks[0].kind, ClipSubTrackKind::Clip);
        EXPECT_EQ(safe.subTracks[1].start, 0.0f);
        EXPECT_EQ(safe.subTracks[1].speed, 1.0f);
        EXPECT_EQ(safe.subTracks[2].speed, 1.0f);
        EXPECT_EQ(safe.subTracks[3].start, ClipLimits::kMaxTime);
        EXPECT_EQ(safe.subTracks[3].speed, 0.5f);
        EXPECT_FLOAT_EQ(safe.Duration(), ClipLimits::kMaxTime);
    }

    TEST_F(AnimationClipLoadTest, DurationCoversEventsAndTheStartOfSubTracks) {
        AnimationClip clip = ClipOf({FloatTrack("a", {Key(0.0f, 0.0f), Key(1.0f, 1.0f)})});
        EXPECT_FLOAT_EQ(clip.Duration(), 1.0f);
        clip.events.push_back(EventKey("e", 2.0f));
        EXPECT_FLOAT_EQ(clip.Duration(), 2.0f);
        clip.subTracks.push_back(SubTrack("c", 4.0f));
        EXPECT_FLOAT_EQ(clip.Duration(), 4.0f);
    }

    TEST_F(AnimationClipLoadTest, SanitizingDropsAndClampsParticleAndSoundSubTracks) {
        constexpr float kNaN = std::numeric_limits<float>::quiet_NaN();
        AnimationClip clip;
        clip.subTracks = {ParticleSubTrack("child/A", 1.0f, 0.0f),
                          ParticleSubTrack("child/B", 1.0f, kNaN),
                          ParticleSubTrack("child/C", 1.0f, 2.0f),
                          ParticleSubTrack("", 0.5f, 1.0e9f),
                          ParticleSubTrack(String(ClipLimits::kMaxTargetBytes + 1, 't'), 0.0f, 1.0f),
                          SoundSubTrack("", 1.0f),
                          SoundSubTrack("a.wav", 1.0f, 7.0f),
                          SoundSubTrack("b.wav", 1.0f, kNaN),
                          SoundSubTrack("c.wav", 1.0f, -1.0f),
                          SoundSubTrack(String(ClipLimits::kMaxTargetBytes + 1, 't'), 0.0f)};
        const AnimationClip safe = clip.Sanitized();
        ASSERT_EQ(safe.subTracks.size(), 5U);
        EXPECT_EQ(safe.subTracks[0].target, "child/C");
        EXPECT_EQ(safe.subTracks[0].length, 2.0f);
        EXPECT_TRUE(safe.subTracks[1].target.empty());
        EXPECT_EQ(safe.subTracks[1].length, ClipLimits::kMaxTime);
        EXPECT_EQ(safe.subTracks[2].volume, 1.0f);
        EXPECT_EQ(safe.subTracks[3].volume, 1.0f);
        EXPECT_EQ(safe.subTracks[4].volume, 0.0f);
        EXPECT_EQ(clip.Sanitized().Sanitized().subTracks.size(), 5U);
    }

    TEST_F(AnimationClipLoadTest, ASpeedOutOfBoundsIsRefusedForNestedClipsOnlyAndSanitizedToOneForEveryKind) {
        constexpr float kNaN = std::numeric_limits<float>::quiet_NaN();
        AnimationClip clip;
        ClipSubTrack particle = ParticleSubTrack("", 0.0f, 1.0f);
        particle.speed = -std::numeric_limits<float>::infinity();  // a text cannot write it, so a clip that was read must not hold it
        ClipSubTrack sound = SoundSubTrack("a.wav", 0.0f);
        sound.speed = 1000.0f;
        clip.subTracks = {particle, sound};
        const AnimationClip safe = clip.Sanitized();
        EXPECT_EQ(safe.subTracks.at(0).speed, 1.0f);
        EXPECT_EQ(safe.subTracks.at(1).speed, 1.0f);
        const auto quiet = LoadXml(R"(<Clip><subTracks><subTrack kind="Particle" length="1" speed="1000"/></subTracks></Clip>)");
        ASSERT_TRUE(quiet.has_value()) << Lines(quiet.error()).c_str();
        EXPECT_EQ(quiet->subTracks.at(0).speed, 1.0f);
        EXPECT_TRUE(ClipLimits::IsValidSubTrackSpeed(ClipLimits::kMinSubTrackSpeed));
        EXPECT_TRUE(ClipLimits::IsValidSubTrackSpeed(ClipLimits::kMaxSubTrackSpeed));
        EXPECT_FALSE(ClipLimits::IsValidSubTrackSpeed(0.0f));
        EXPECT_FALSE(ClipLimits::IsValidSubTrackSpeed(kNaN));
        EXPECT_FALSE(ClipLimits::IsValidSubTrackSpeed(std::numeric_limits<float>::infinity()));
    }

    TEST_F(AnimationClipLoadTest, DurationOfAParticleSubTrackCoversItsStretchAndOfASoundItsStart) {
        AnimationClip clip;
        clip.subTracks.push_back(ParticleSubTrack("", 1.0f, 2.0f));
        EXPECT_FLOAT_EQ(clip.Duration(), 3.0f);
        clip.subTracks.push_back(SoundSubTrack("a.wav", 5.0f));
        EXPECT_FLOAT_EQ(clip.Duration(), 5.0f);
    }

    TEST_F(AnimationClipLoadTest, SanitizingCutsEventsAndSubTracksBeyondTheLimits) {
        AnimationClip clip;
        for (size_t i = 0; i < ClipLimits::kMaxEvents + 3; ++i) {
            clip.events.push_back(EventKey("e", 0.0f));
        }
        for (size_t i = 0; i < ClipLimits::kMaxSubTracks + 3; ++i) {
            clip.subTracks.push_back(SubTrack("c"));
        }
        const AnimationClip safe = clip.Sanitized();
        EXPECT_EQ(safe.events.size(), ClipLimits::kMaxEvents);
        EXPECT_EQ(safe.subTracks.size(), ClipLimits::kMaxSubTracks);
    }

    TEST_F(AnimationClipLoadTest, EventsAndSubTracksOverTheLimitsOrMalformedAreRefusedOncePerCause) {
        String events = "<Clip><events>";
        for (size_t i = 0; i <= ClipLimits::kMaxEvents; ++i) {
            events += "<event name=\"e\" time=\"0\"/>";
        }
        events += "</events></Clip>";
        const Vector<String> manyEvents = RefusalOf(events);
        ASSERT_EQ(manyEvents.size(), 1U) << Lines(manyEvents).c_str();
        EXPECT_TRUE(Says(manyEvents[0], "257 events, at most 256")) << manyEvents[0].c_str();

        String subTracks = "<Clip><subTracks>";
        for (size_t i = 0; i <= ClipLimits::kMaxSubTracks; ++i) {
            subTracks += "<subTrack clip=\"c\"/>";
        }
        subTracks += "</subTracks></Clip>";
        const Vector<String> manySubTracks = RefusalOf(subTracks);
        ASSERT_EQ(manySubTracks.size(), 1U) << Lines(manySubTracks).c_str();
        EXPECT_TRUE(Says(manySubTracks[0], "33 sub-tracks, at most 32")) << manySubTracks[0].c_str();

        const Vector<String> nameless = RefusalOf(R"(<Clip><events><event time="1"/></events></Clip>)");
        ASSERT_EQ(nameless.size(), 1U) << Lines(nameless).c_str();
        EXPECT_TRUE(Says(nameless[0], "event 0 has no name")) << nameless[0].c_str();

        const Vector<String> longName = RefusalOf(Format(R"(<Clip><events><event name="{}"/></events></Clip>)", String(ClipLimits::kMaxEventNameBytes + 1, 'n')));
        ASSERT_EQ(longName.size(), 1U) << Lines(longName).c_str();
        EXPECT_TRUE(Says(longName[0], "event 0 has a name of 65 bytes, at most 64")) << longName[0].c_str();

        const Vector<String> noClip = RefusalOf(R"(<Clip><subTracks><subTrack start="1"/></subTracks></Clip>)");
        ASSERT_EQ(noClip.size(), 1U) << Lines(noClip).c_str();
        EXPECT_TRUE(Says(noClip[0], "sub-track 0 has no clip name")) << noClip[0].c_str();

        const Vector<String> longClip = RefusalOf(Format(R"(<Clip><subTracks><subTrack clip="{}"/></subTracks></Clip>)", String(ClipLimits::kMaxClipNameBytes + 1, 'c')));
        ASSERT_EQ(longClip.size(), 1U) << Lines(longClip).c_str();
        EXPECT_TRUE(Says(longClip[0], "sub-track 0 has a clip name of 257 bytes, at most 256")) << longClip[0].c_str();

        const Vector<String> speed = RefusalOf(R"(<Clip><subTracks><subTrack clip="c" speed="0"/><subTrack clip="c" speed="1000"/><subTrack clip="c" speed="2"/></subTracks></Clip>)");
        ASSERT_EQ(speed.size(), 2U) << Lines(speed).c_str();
        EXPECT_TRUE(Says(speed[0], "sub-track 0 has a speed of 0")) << speed[0].c_str();
        EXPECT_TRUE(Says(speed[1], "sub-track 1 has a speed of 1000")) << speed[1].c_str();

        const Vector<String> kind = RefusalOf(R"(<Clip><subTracks><subTrack clip="c" kind="Bogus"/></subTracks></Clip>)");
        ASSERT_EQ(kind.size(), 1U) << Lines(kind).c_str();
        EXPECT_TRUE(Says(kind[0], "subTracks[0].kind")) << kind[0].c_str();

        const Vector<String> particle =
            RefusalOf(R"(<Clip><subTracks><subTrack kind="Particle" target="child/A"/><subTrack kind="Particle" length="-1"/><subTrack kind="Particle" length="1"/></subTracks></Clip>)");
        ASSERT_EQ(particle.size(), 2U) << Lines(particle).c_str();
        EXPECT_TRUE(Says(particle[0], "sub-track 0 is a particle effect with a length of 0")) << particle[0].c_str();
        EXPECT_TRUE(Says(particle[1], "sub-track 1 is a particle effect with a length of -1")) << particle[1].c_str();

        const Vector<String> sound = RefusalOf(R"(<Clip><subTracks><subTrack kind="Sound"/><subTrack kind="Sound" target="a.wav"/></subTracks></Clip>)");
        ASSERT_EQ(sound.size(), 1U) << Lines(sound).c_str();
        EXPECT_TRUE(Says(sound[0], "sub-track 0 is a sound with no target")) << sound[0].c_str();

        const String longTarget(ClipLimits::kMaxTargetBytes + 1, 't');
        const Vector<String> target =
            RefusalOf(Format(R"(<Clip><subTracks><subTrack kind="Sound" target="{}"/><subTrack kind="Particle" length="1" target="{}"/></subTracks></Clip>)", longTarget, longTarget));
        ASSERT_EQ(target.size(), 2U) << Lines(target).c_str();
        EXPECT_TRUE(Says(target[0], "sub-track 0 has a target of 257 bytes, at most 256")) << target[0].c_str();
        EXPECT_TRUE(Says(target[1], "sub-track 1 has a target of 257 bytes, at most 256")) << target[1].c_str();

        // A particle or sound sub-track names no clip and has no speed to check
        EXPECT_TRUE(LoadXml(R"(<Clip><subTracks><subTrack kind="Particle" length="1" speed="0"/></subTracks></Clip>)").has_value());
    }

    TEST_F(AnimationClipLoadTest, AWrongDocumentElementIsRefused) {
        const Vector<String> problems = RefusalOf("<Bindings/>");
        ASSERT_EQ(problems.size(), 1U) << Lines(problems).c_str();
        EXPECT_TRUE(Says(problems[0], "the document element is 'Bindings', not 'Clip'")) << problems[0].c_str();
    }

    TEST_F(AnimationClipLoadTest, AnUnknownKindABadNumberAndAnUnknownKeyEachNameTheClip) {
        const Vector<String> kind = RefusalOf(R"(<Clip><tracks><track path="a" kind="Quat"><keys><key time="0"/></keys></track></tracks></Clip>)");
        ASSERT_EQ(kind.size(), 1U) << Lines(kind).c_str();
        EXPECT_TRUE(Says(kind[0], "tracks[0].kind")) << kind[0].c_str();

        const Vector<String> number = RefusalOf(R"(<Clip><tracks><track path="a" kind="Float"><keys><key time="soon" value="1"/></keys></track></tracks></Clip>)");
        ASSERT_EQ(number.size(), 1U) << Lines(number).c_str();
        EXPECT_TRUE(Says(number[0], "time")) << number[0].c_str();

        const Vector<String> key = RefusalOf(R"(<Clip repat="3"><tracks/></Clip>)");
        ASSERT_EQ(key.size(), 1U) << Lines(key).c_str();
        EXPECT_TRUE(Says(key[0], "repat")) << key[0].c_str();
    }

    TEST_F(AnimationClipLoadTest, AMessageThatQuotesTheFileIsOneShortLine) {
        const Vector<String> lines = RefusalOf("<Clip><tracks><track path=\"a&#10;b&#1;\" kind=\"Float\"/></tracks></Clip>");
        ASSERT_EQ(lines.size(), 1U) << Lines(lines).c_str();
        EXPECT_TRUE(Says(lines[0], "track 0 ('a?b?') has no key")) << lines[0].c_str();

        const Vector<String> longLines = RefusalOf(Format(R"(<Clip><tracks><track path="a" kind="{}"/></tracks></Clip>)", String(ClipLimits::kMaxProblemBytes * 2, 'p')));
        ASSERT_FALSE(longLines.empty());
        for (const String& line : longLines) {
            EXPECT_LE(line.size(), ClipLimits::kMaxProblemBytes);
        }

        // Each shift puts the cut at another byte of a character of three
        for (size_t shift = 0; shift < 3; ++shift) {
            String path(shift, 'p');
            while (path.size() < ClipLimits::kMaxProblemBytes) {
                path += "\xE2\x82\xAC";
            }
            const Vector<String> cut = RefusalOf(Format(R"(<Clip><tracks><track path="{}" kind="Float"/></tracks></Clip>)", path));
            ASSERT_FALSE(cut.empty());
            for (const String& line : cut) {
                size_t pos = 0;
                while (pos < line.size()) {
                    ASSERT_NE(Utf8::DecodeNext(line, pos), Utf8::kReplacement) << "shift " << shift;
                }
            }
        }
    }

    TEST_F(AnimationClipLoadTest, ATrackWithNoKeyAndOneOverTheLimitsAreRefused) {
        const Vector<String> empty = RefusalOf(R"(<Clip><tracks><track path="a/b" kind="Float"/></tracks></Clip>)");
        ASSERT_EQ(empty.size(), 1U) << Lines(empty).c_str();
        EXPECT_TRUE(Says(empty[0], "track 0 ('a/b') has no key")) << empty[0].c_str();

        String xml = R"(<Clip><tracks><track path="a" kind="Float"><keys>)";
        for (size_t i = 0; i <= ClipLimits::kMaxKeysPerTrack; ++i) {
            xml += "<key time=\"0\"/>";
        }
        xml += "</keys></track></tracks></Clip>";
        const Vector<String> keys = RefusalOf(xml);
        ASSERT_EQ(keys.size(), 1U) << Lines(keys).c_str();
        EXPECT_TRUE(Says(keys[0], "at most")) << keys[0].c_str();
    }

    TEST_F(AnimationClipLoadTest, AMissingConfigIsARefusalAndOneErrorInTheLog) {
        const LogRecorder log;
        const auto missing = Load("NoSuchClip");
        ASSERT_FALSE(missing.has_value());
        ASSERT_EQ(missing.error().size(), 1U);
        EXPECT_TRUE(Says(missing.error()[0], "Clip 'NoSuchClip': there is no such config")) << missing.error()[0].c_str();
        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Error, {"Clip 'NoSuchClip'"}), 1U);
    }

    TEST_F(AnimationClipLoadTest, ReadClipConfigRefusesWithTheMessagesOfLoadClipAndLogsNone) {
        WriteFile(_folder / "ClipLoadTestClip.xml", R"(<Clip repat="3"><tracks><track path="a/b" kind="Float"/></tracks></Clip>)");
        WriteFile(_folder / "ClipLoadTestGood.xml", R"(<Clip repeat="2"><tracks/></Clip>)");
        const Vector<String> loaded = Load(kName).error();
        ASSERT_GE(loaded.size(), 1U);

        const LogRecorder log;
        const auto quiet = ReadQuietly(kName);
        ASSERT_FALSE(quiet.has_value());
        EXPECT_EQ(quiet.error(), loaded);
        const auto missing = ReadQuietly("NoSuchClip");
        ASSERT_FALSE(missing.has_value());
        EXPECT_TRUE(Says(At(missing.error(), 0), "Clip 'NoSuchClip': there is no such config"));
        const auto good = ReadQuietly("ClipLoadTestGood");
        ASSERT_TRUE(good.has_value());
        EXPECT_EQ(good->repeat, 2);
        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Error, {"Clip '"}), 0U);
    }

    TEST_F(AnimationClipLoadTest, ACookedConfigOfAnotherTypeIsRefused) {
        const auto loaded = LoadBin(StampedContentBytes(ParticleEffect::GetStaticTypeName(), ParticleEffect()));
        ASSERT_FALSE(loaded.has_value());
        ASSERT_EQ(loaded.error().size(), 1U);
        EXPECT_TRUE(Says(loaded.error()[0], "the cooked config holds a 'ParticleEffect', not a 'AnimationClip'")) << loaded.error()[0].c_str();
    }

    TEST_F(AnimationClipLoadTest, TheExampleClipIsTheOneTheDocQuotes) {
        const Path path = CoreManager::GetFileSystem().ResolvePath(kClipsDoc);
        ASSERT_FALSE(path.Empty()) << kClipsDoc;
        EXPECT_NE(ReadFile(path).find(kExampleClip), String::npos) << "Clips/CLAUDE.md must quote the example clip of AnimationClipLoadTest verbatim";
    }

}  // namespace BECore::Tests
