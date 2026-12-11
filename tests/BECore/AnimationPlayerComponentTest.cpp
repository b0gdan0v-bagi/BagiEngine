// AnimationPlayerComponent (BECore/Scene/Components): the owner of a clip in a scene: its two sources, the handle it holds, what ends it,
// the findings of content_validate and the methods a control client reaches by name.

#include <BECore/Animation/TweenManager.h>
#include <BECore/ClipTestHelpers.h>
#include <BECore/ClipTestTypes.h>
#include <BECore/Config/ConfigManager.h>
#include <BECore/Control/JsonDeserializer.h>
#include <BECore/Control/JsonStreamSerializer.h>
#include <BECore/Control/JsonWriter.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Logger/LogEvent.h>
#include <BECore/Reflection/MethodCall.h>
#include <BECore/Reflection/PropertyAccess.h>
#include <BECore/Reflection/TypedRef.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Scene/ComponentProblems.h>
#include <BECore/Scene/Components/AnimationPlayerComponent.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNode.h>
#include <Common/AllocCheck.h>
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

    using namespace ClipTest;

    namespace {

        // Frame times and key times are powers of two, so the sums and the interpolated numbers are exact
        constexpr float kFrame = 0.25f;

        // `RampBody` writes the probe's `speed` from 0 to 8 in one second: two a frame. `SlowBody` goes to 4 in the same time.
        constexpr const char* kRampTracks = R"(<tracks><track path="component/ClipProbe/speed" kind="Float"><keys><key time="0" value="0"/><key time="1" value="8"/></keys></track></tracks>)";
        constexpr const char* kSlowTracks = R"(<tracks><track path="component/ClipProbe/speed" kind="Float"><keys><key time="0" value="0"/><key time="1" value="4"/></keys></track></tracks>)";

        String ClipText(const char* tracks, const char* attributes = "") {
            return Format("<clip {}>{}</clip>", attributes, tracks);
        }

        String SceneXml(StringView nodes) {
            return Format(R"(<SceneManager><scenes><scene type="Scene" name="Main"><nodes>{}</nodes></scene></scenes></SceneManager>)", nodes);
        }

        /// A node of the name with a probe and a player whose attributes and children are as given
        String PlayerNode(StringView name, StringView playerAttributes, StringView playerBody = {}) {
            return Format(R"(<node name="{}"><components><component type="ClipProbe"/><component type="AnimationPlayerComponent" {}>{}</component></components></node>)", name, playerAttributes,
                          playerBody);
        }

        PropertyValue Num(double value) {
            return PropertyValue(std::in_place_type<double>, value);
        }

        PropertyValue Text(StringView value) {
            return PropertyValue(std::in_place_type<String>, String(value.data(), value.size()));
        }

        /// What a method wrote, as the text of one JSON object
        class ResultText {
        public:
            ISerializer& Serializer() {
                return _serializer;
            }

            String Take() {
                _serializer.Finish();
                return _text;
            }

        private:
            String _text;
            JsonWriter _writer{_text};
            JsonStreamSerializer _serializer{_writer};
        };

    }  // namespace

    class AnimationPlayerComponentTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            _folder = TestTempDirectory("player_clips");
            MakeEmptyDirectory(_folder);
        }

        void TearDown() override {
            EngineEnvironment::UseSceneManager({});
            _manager.Reset();
            CoreManager::GetTweens().Clear();
            if (_original) {
                _mine = EngineEnvironment::UseConfigManager(std::move(_original));
                _mine.reset();
            }
            RemoveDirectory(_folder);
        }

        /// The clip configs of the case, by stem; the game's config manager reads them until the case ends
        void ProvideClips(std::initializer_list<Pair<StringView, StringView>> clips) {
            for (const auto& [name, text] : clips) {
                WriteFile(_folder / Format("{}.xml", name), text);
            }
            ASSERT_TRUE(_fileSystem.Mount(MountPoints::config, _folder));
            _mine = MakeUnique<ConfigManager>(_fileSystem);
            _mine->Initialize();
            _original = EngineEnvironment::UseConfigManager(std::move(_mine));
        }

        void Load(StringView nodes) {
            XmlDeserializer reader;
            ASSERT_TRUE(reader.LoadFromString(SceneXml(nodes)));
            _manager = New<SceneManager>();
            _manager->Deserialize(reader);
            ASSERT_FALSE(reader.HasErrors());
            _manager->Initialize();
        }

        Scene& Main() {
            return Require(_manager->GetSceneByName("Main"_intern));
        }

        IntrusivePtr<SceneNode> NodeNamed(StringView name, SceneNode* below = nullptr) {
            for (const IntrusivePtr<SceneNode>& node : (below != nullptr ? *below : Main().GetRootNode()).GetChildren()) {
                if (node->GetName().ToStringView() == name) {
                    return node;
                }
            }
            ADD_FAILURE() << "no node " << String(name).c_str();
            return {};
        }

        static AnimationPlayerComponent& Player(const IntrusivePtr<SceneNode>& node) {
            return Require(node->GetComponent<AnimationPlayerComponent>());
        }

        static ClipProbe& Probe(const IntrusivePtr<SceneNode>& node) {
            return Require(node->GetComponent<ClipProbe>());
        }

        static void Frames(int count) {
            for (int frame = 0; frame < count; ++frame) {
                CoreManager::GetTweens().Advance(kFrame);
            }
        }

        /// A write of a field by name, as `scene_set` does it: the checked write, then the component is told
        static bool Write(AnimationPlayerComponent& player, StringView field, const PropertyValue& value) {
            const auto written = SetProperty(TypedRef::Of(player), field, value, {.allowInterning = true});
            if (written.has_value()) {
                player.OnPropertyWritten(field.substr(0, field.find_first_of(".[")));
            }
            return written.has_value();
        }

        Path _folder;
        FileSystem _fileSystem;
        UniquePtr<ConfigManager> _mine;
        UniquePtr<ConfigManager> _original;
        IntrusivePtr<SceneManager> _manager;
    };

    TEST_F(AnimationPlayerComponentTest, PlayOnStartPlaysAtAttachAndTheFirstFrameWrites) {
        Load(PlayerNode("A", "", ClipText(kRampTracks)));
        const IntrusivePtr<SceneNode> node = NodeNamed("A");
        EXPECT_TRUE(Player(node).IsPlaying());
        EXPECT_EQ(Probe(node)._speed, 0.0f) << "nothing is written before the first frame";
        Frames(1);
        EXPECT_EQ(Probe(node)._speed, 2.0f);
    }

    TEST_F(AnimationPlayerComponentTest, WithoutPlayOnStartNothingPlaysUntilPlayIsCalled) {
        Load(PlayerNode("A", R"(playOnStart="false")", ClipText(kRampTracks)));
        const IntrusivePtr<SceneNode> node = NodeNamed("A");
        EXPECT_FALSE(Player(node).IsPlaying());
        Frames(2);
        EXPECT_EQ(Probe(node)._speed, 0.0f);
        EXPECT_TRUE(Player(node).Play());
        Frames(1);
        EXPECT_EQ(Probe(node)._speed, 2.0f);
    }

    TEST_F(AnimationPlayerComponentTest, AClipByNameAndAnEmbeddedOneThatSayTheSamePlayTheSame) {
        ProvideClips({{"Ramp", R"(<Clip><tracks><track path="component/ClipProbe/speed" kind="Float"><keys><key time="0" value="0"/><key time="1" value="8"/></keys></track></tracks></Clip>)"}});
        Load(Format("{}{}", PlayerNode("ByName", R"(clipName="Ramp")"), PlayerNode("Embedded", "", ClipText(kRampTracks))));
        const IntrusivePtr<SceneNode> byName = NodeNamed("ByName");
        const IntrusivePtr<SceneNode> embedded = NodeNamed("Embedded");
        for (int frame = 0; frame < 5; ++frame) {
            Frames(1);
            EXPECT_EQ(Probe(byName)._speed, Probe(embedded)._speed) << frame;
        }
        EXPECT_EQ(Probe(byName)._speed, 8.0f);
    }

    TEST_F(AnimationPlayerComponentTest, TheNameWinsOverAnEmbeddedClipAndAnEmptyNameFallsBackToIt) {
        ProvideClips({{"Slow", R"(<Clip><tracks><track path="component/ClipProbe/speed" kind="Float"><keys><key time="0" value="0"/><key time="1" value="4"/></keys></track></tracks></Clip>)"}});
        Load(PlayerNode("A", R"(clipName="Slow")", ClipText(kRampTracks)));
        const IntrusivePtr<SceneNode> node = NodeNamed("A");
        Frames(1);
        EXPECT_EQ(Probe(node)._speed, 1.0f) << "the config, not the embedded clip";

        ASSERT_TRUE(Write(Player(node), "clipName", Text("")));
        Frames(1);
        EXPECT_EQ(Probe(node)._speed, 2.0f) << "a write of the name changes nothing for the clip that plays";
        EXPECT_TRUE(Player(node).Play());
        Frames(1);
        EXPECT_EQ(Probe(node)._speed, 2.0f);
        EXPECT_EQ(Player(node).GetTime(), kFrame) << "the embedded clip, from its start";
    }

    TEST_F(AnimationPlayerComponentTest, AWriteOfTheClipTakesEffectAtTheNextPlay) {
        Load(PlayerNode("A", R"(playOnStart="false")", ClipText(kRampTracks)));
        const IntrusivePtr<SceneNode> node = NodeNamed("A");
        ASSERT_TRUE(Player(node).Play());
        ASSERT_TRUE(Write(Player(node), "clip.tracks[0].keys[1].value", Num(16.0)));
        Frames(1);
        EXPECT_EQ(Probe(node)._speed, 2.0f) << "the playing clip is the one that was read";
        ASSERT_TRUE(Player(node).Play());
        Frames(1);
        EXPECT_EQ(Probe(node)._speed, 4.0f);
    }

    TEST_F(AnimationPlayerComponentTest, APlayOverAPlayingClipRestartsItAndLeavesOneTweenLive) {
        Load(PlayerNode("A", "", ClipText(kRampTracks)));
        const IntrusivePtr<SceneNode> node = NodeNamed("A");
        Frames(2);
        EXPECT_EQ(Player(node).GetTime(), 0.5f);
        EXPECT_EQ(CoreManager::GetTweens().GetActiveCount(), 1U);
        ASSERT_TRUE(Player(node).Play());
        EXPECT_EQ(CoreManager::GetTweens().GetActiveCount(), 1U);
        EXPECT_EQ(Player(node).GetTime(), 0.0f);
        Frames(1);
        EXPECT_EQ(Probe(node)._speed, 2.0f);
    }

    TEST_F(AnimationPlayerComponentTest, IsPlayingFollowsAPlayAFinishAStopAndALoop) {
        Load(Format("{}{}", PlayerNode("Once", "", ClipText(kRampTracks)), PlayerNode("Loop", "", ClipText(kRampTracks, R"(loop="true")"))));
        const IntrusivePtr<SceneNode> once = NodeNamed("Once");
        const IntrusivePtr<SceneNode> loop = NodeNamed("Loop");
        Frames(3);
        EXPECT_TRUE(Player(once).IsPlaying());
        Frames(1);
        EXPECT_FALSE(Player(once).IsPlaying());
        EXPECT_EQ(Player(once).GetTime(), 1.0f) << "the length of the run once it has finished";
        EXPECT_EQ(Probe(once)._speed, 8.0f);

        Frames(9);
        EXPECT_TRUE(Player(loop).IsPlaying()) << "a loop ends only by a stop";
        Frames(1);
        const float held = Probe(loop)._speed;
        Player(loop).Stop();
        EXPECT_FALSE(Player(loop).IsPlaying());
        EXPECT_EQ(Player(loop).GetTime(), 0.0f);
        Frames(2);
        EXPECT_EQ(Probe(loop)._speed, held) << "a stop leaves the last value";
        EXPECT_FALSE(Player(loop).Seek(0.5f)) << "nothing plays";
    }

    TEST_F(AnimationPlayerComponentTest, ASeekBackAndForthEqualsAFreshPlayToThatTime) {
        Load(PlayerNode("A", "", ClipText(kRampTracks)));
        const IntrusivePtr<SceneNode> node = NodeNamed("A");
        for (const float time : {0.5f, 0.25f, 0.75f, 0.0f, 1.0f}) {
            SCOPED_TRACE(time);
            ASSERT_TRUE(Player(node).Play());
            ASSERT_TRUE(Player(node).Seek(time)) << "the writes are immediate";
            const float fresh = Probe(node)._speed;
            EXPECT_EQ(fresh, 8.0f * time);
            EXPECT_EQ(Player(node).GetTime(), time);
        }
    }

    TEST_F(AnimationPlayerComponentTest, ASpeedChangesThePaceOfTheClipThatPlaysAndARefusedOneChangesNothing) {
        Load(PlayerNode("A", "", ClipText(kRampTracks)));
        const IntrusivePtr<SceneNode> node = NodeNamed("A");
        AnimationPlayerComponent& player = Player(node);
        EXPECT_TRUE(player.SetSpeed(2.0f));
        Frames(1);
        EXPECT_EQ(Probe(node)._speed, 4.0f) << "half a second of the clip in one frame";

        ASSERT_TRUE(Write(player, "speed", Num(0.5)));
        Frames(1);
        EXPECT_EQ(Probe(node)._speed, 5.0f) << "the pace goes on from where the clip stood";

        for (const float refused : {0.0f, -1.0f, std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity(), 1000.0f}) {
            EXPECT_FALSE(player.SetSpeed(refused)) << refused;
        }
        EXPECT_EQ(player._speed, 0.5f);
        EXPECT_FALSE(Write(player, "speed", Num(0.0)));
        EXPECT_EQ(player._speed, 0.5f);
        Frames(1);
        EXPECT_EQ(Probe(node)._speed, 6.0f);
    }

    TEST_F(AnimationPlayerComponentTest, TheSpeedOfTheFieldIsTheSpeedOfThePlay) {
        Load(PlayerNode("A", R"(speed="2")", ClipText(kRampTracks)));
        Frames(1);
        EXPECT_EQ(Probe(NodeNamed("A"))._speed, 4.0f);
    }

    TEST_F(AnimationPlayerComponentTest, ATrackNamesTheNodeOfThePlayerAndOneOfItsChildren) {
        Load(R"(<node name="P"><components><component type="ClipProbe"/>
  <component type="AnimationPlayerComponent"><clip><tracks>
    <track path="component/ClipProbe/speed" kind="Float"><keys><key time="0" value="0"/><key time="1" value="8"/></keys></track>
    <track path="child/C/component/ClipProbe/speed" kind="Float"><keys><key time="0" value="0"/><key time="1" value="4"/></keys></track>
  </tracks></clip></component></components>
  <children><node name="C"><components><component type="ClipProbe"/></components></node></children></node>)");
        const IntrusivePtr<SceneNode> parent = NodeNamed("P");
        Frames(2);
        EXPECT_EQ(Probe(parent)._speed, 4.0f);
        EXPECT_EQ(Probe(NodeNamed("C", parent.Get()))._speed, 2.0f);
    }

    TEST_F(AnimationPlayerComponentTest, TheNodeTheComponentOrTheSceneGoingAwayCancelsTheClipAndFreesWhatItHeld) {
        // The clip writes a field of the player's own node, among them the player: its setters hold the component the handle belongs to
        constexpr const char* kSelfTracks =
            R"(<tracks><track path="component/ClipProbe/speed" kind="Float"><keys><key time="0" value="0"/><key time="1" value="8"/></keys></track><track path="component/AnimationPlayerComponent/playOnStart" kind="Bool"><keys><key time="0" on="true"/></keys></track></tracks>)";
        Load(Format("{}{}{}", PlayerNode("Removed", "", ClipText(kSelfTracks)), PlayerNode("Stripped", "", ClipText(kSelfTracks)), PlayerNode("Kept", "", ClipText(kSelfTracks))));
        IntrusivePtr<SceneNode> removed = NodeNamed("Removed");
        IntrusivePtr<SceneNode> stripped = NodeNamed("Stripped");
        IntrusivePtr<SceneNode> kept = NodeNamed("Kept");
        const IntrusivePtr<AnimationPlayerComponent> removedPlayer = removed->GetComponent<AnimationPlayerComponent>();
        const IntrusivePtr<ClipProbe> removedProbe = removed->GetComponent<ClipProbe>();
        const IntrusivePtr<AnimationPlayerComponent> strippedPlayer = stripped->GetComponent<AnimationPlayerComponent>();
        const IntrusivePtr<ClipProbe> strippedProbe = stripped->GetComponent<ClipProbe>();
        const IntrusivePtr<AnimationPlayerComponent> keptPlayer = kept->GetComponent<AnimationPlayerComponent>();
        const IntrusivePtr<ClipProbe> keptProbe = kept->GetComponent<ClipProbe>();
        Frames(1);
        ASSERT_EQ(removedProbe->_speed, 2.0f);
        ASSERT_EQ(CoreManager::GetTweens().GetActiveCount(), 3U);

        Main().GetRootNode().RemoveChild(removed.Get());
        removed.Reset();
        stripped->RemoveComponent(PoolString::Intern(AnimationPlayerComponent::GetStaticTypeName()));
        EXPECT_EQ(CoreManager::GetTweens().GetActiveCount(), 1U);
        EXPECT_FALSE(removedPlayer->IsPlaying());
        EXPECT_FALSE(strippedPlayer->IsPlaying());
        Frames(1);
        EXPECT_EQ(removedProbe->_speed, 2.0f) << "nothing is written after the node was removed";
        EXPECT_EQ(strippedProbe->_speed, 2.0f) << "nor after the player was removed";
        EXPECT_EQ(keptProbe->_speed, 4.0f);
        EXPECT_EQ(strippedPlayer->GetRefCount(), 1) << "the cancel breaks the cycle of the handle, its setters and the player";

        stripped.Reset();
        kept.Reset();
        _manager.Reset();
        EXPECT_EQ(CoreManager::GetTweens().GetActiveCount(), 0U);
        EXPECT_FALSE(keptPlayer->IsPlaying());
        EXPECT_EQ(keptPlayer->GetRefCount(), 1) << "a scene destroyed while a clip plays";
        EXPECT_EQ(removedPlayer->GetRefCount(), 1);
        EXPECT_EQ(keptProbe->GetRefCount(), 1);
        EXPECT_EQ(removedProbe->GetRefCount(), 1);
    }

    TEST_F(AnimationPlayerComponentTest, ADisabledComponentStopsItsClipAndAnEnabledOneDoesNotStartOne) {
        Load(PlayerNode("A", "", ClipText(kRampTracks)));
        const IntrusivePtr<SceneNode> node = NodeNamed("A");
        Frames(1);
        Player(node).SetEnabled(false);
        EXPECT_FALSE(Player(node).IsPlaying());
        Frames(1);
        EXPECT_EQ(Probe(node)._speed, 2.0f);
        Player(node).SetEnabled(true);
        EXPECT_FALSE(Player(node).IsPlaying());
    }

    TEST_F(AnimationPlayerComponentTest, ADisabledComponentDoesNotPlayOnStart) {
        Load(PlayerNode("A", R"(enabled="false")", ClipText(kRampTracks)));
        EXPECT_FALSE(Player(NodeNamed("A")).IsPlaying());
    }

    TEST_F(AnimationPlayerComponentTest, AClipThatCannotBeHadIsOneLoggedErrorAndPlayIsFalse) {
        ProvideClips({{"Broken", R"(<Clip repat="3"><tracks/></Clip>)"}});
        const LogRecorder log;
        Load(Format("{}{}{}", PlayerNode("Missing", R"(clipName="NoSuchClip")"), PlayerNode("Broken", R"(clipName="Broken")"), PlayerNode("Empty", "")));
        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Error, {"node 'Missing'", "NoSuchClip"}), 1U) << "the load goes on, and says which node and which config";
        EXPECT_EQ(log.Count(LogLevel::Error, {"node 'Broken'", "'Broken'", "repat"}), 1U);
        EXPECT_EQ(log.Count(LogLevel::Error, {"node 'Empty'"}), 1U);

        for (const char* name : {"Missing", "Broken", "Empty"}) {
            const IntrusivePtr<SceneNode> node = NodeNamed(name);
            EXPECT_FALSE(Player(node).IsPlaying()) << name;
            EXPECT_FALSE(Player(node).Play()) << name;
        }
        EXPECT_EQ(CoreManager::GetTweens().GetActiveCount(), 0U);
    }

    TEST_F(AnimationPlayerComponentTest, ReportProblemsFindsWhatPlayClipWouldSkipAndWhatCannotBeRead) {
        ProvideClips({{"Good", R"(<Clip><tracks><track path="component/ClipProbe/speed" kind="Float"><keys><key time="0" value="0"/></keys></track></tracks></Clip>)"},
                      {"Bad", R"(<Clip><tracks><track path="component/ClipProbe/ghost" kind="Float"><keys><key time="0" value="0"/></keys></track></tracks></Clip>)"},
                      {"Refused", R"(<Clip repat="3"><tracks/></Clip>)"}});
        Load(Format(
            "{}{}{}{}{}", PlayerNode("Good", R"(clipName="Good")"), PlayerNode("Bad", R"(clipName="Bad")"), PlayerNode("Refused", R"(clipName="Refused")"),
            PlayerNode("Missing", R"(clipName="NoSuchClip")"),
            PlayerNode(
                "Embedded", "",
                ClipText(
                    R"(<tracks><track path="component/ClipProbe/speed" kind="Float"><keys><key time="0" value="0"/></keys></track><track path="child/ghost/component/ClipProbe/speed" kind="Float"><keys><key time="0" value="0"/></keys></track></tracks>)"))));
        const LogRecorder log;
        const auto problemsOf = [this](const char* name) {
            const IntrusivePtr<SceneNode> node = NodeNamed(name);
            ComponentProblems problems;
            Player(node).ReportProblems(*node, problems);
            return problems.GetAll();
        };

        EXPECT_TRUE(problemsOf("Good").empty());

        const Vector<ComponentProblem> bad = problemsOf("Bad");
        ASSERT_EQ(bad.size(), 1U);
        EXPECT_EQ(At(bad, 0).severity, ContentSeverity::Error);
        EXPECT_EQ(At(bad, 0).field, "clipName");
        EXPECT_NE(At(bad, 0).message.find("track 0 ('component/ClipProbe/ghost'): "), String::npos) << At(bad, 0).message.c_str();

        const Vector<ComponentProblem> refused = problemsOf("Refused");
        ASSERT_EQ(refused.size(), 1U);
        EXPECT_EQ(At(refused, 0).field, "clipName");
        EXPECT_NE(At(refused, 0).message.find("repat"), String::npos);

        const Vector<ComponentProblem> missing = problemsOf("Missing");
        ASSERT_EQ(missing.size(), 1U);
        EXPECT_EQ(At(missing, 0).severity, ContentSeverity::Error);
        EXPECT_NE(At(missing, 0).message.find("NoSuchClip"), String::npos);

        const Vector<ComponentProblem> embedded = problemsOf("Embedded");
        ASSERT_EQ(embedded.size(), 1U);
        EXPECT_EQ(At(embedded, 0).field, "clip");
        EXPECT_NE(At(embedded, 0).message.find("track 1 ('child/ghost/component/ClipProbe/speed'): there is no child 'ghost'"), String::npos) << At(embedded, 0).message.c_str();

        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Error, {""}), 0U) << "a check logs nothing";
    }

    TEST_F(AnimationPlayerComponentTest, ReportProblemsSaysWhenThereIsNoClipAndWhenTracksAreCut) {
        Load(Format("{}{}", PlayerNode("Empty", ""), PlayerNode("Big", R"(playOnStart="false")")));
        {
            const IntrusivePtr<SceneNode> node = NodeNamed("Empty");
            ComponentProblems problems;
            Player(node).ReportProblems(*node, problems);
            ASSERT_EQ(problems.GetAll().size(), 1U);
            EXPECT_EQ(At(problems.GetAll(), 0).severity, ContentSeverity::Warning);
            EXPECT_EQ(At(problems.GetAll(), 0).field, "clip");
        }
        const IntrusivePtr<SceneNode> big = NodeNamed("Big");
        for (size_t i = 0; i <= ClipLimits::kMaxTracks; ++i) {
            Player(big)._clip.tracks.push_back(FloatTrack("component/ClipProbe/speed", {Key(0.0f, 1.0f)}));
        }
        ComponentProblems problems;
        Player(big).ReportProblems(*big, problems);
        ASSERT_EQ(problems.GetAll().size(), 1U) << "one finding for the cut, not one for each track";
        EXPECT_EQ(At(problems.GetAll(), 0).severity, ContentSeverity::Error);

        ASSERT_TRUE(Player(big).Play());
        Frames(1);
        EXPECT_EQ(Probe(big)._speed, 1.0f) << "the clip that plays is the sanitized one";
    }

    TEST_F(AnimationPlayerComponentTest, ReportProblemsSaysOnceWhenEventsOrSubTracksAreCut) {
        Load(PlayerNode("Many", R"(playOnStart="false")"));
        const IntrusivePtr<SceneNode> node = NodeNamed("Many");
        for (size_t i = 0; i <= ClipLimits::kMaxEvents; ++i) {
            Player(node)._clip.events.push_back(EventKey("Tick", 0.0f));
        }
        for (size_t i = 0; i <= ClipLimits::kMaxSubTracks; ++i) {
            Player(node)._clip.subTracks.push_back(SubTrack("ClipThatIsNotThere"));
        }
        ComponentProblems problems;
        Player(node).ReportProblems(*node, problems);
        size_t cut = 0;
        for (const auto& problem : problems.GetAll()) {
            cut += problem.message.find("the rest are cut") != String::npos ? 1 : 0;
        }
        EXPECT_EQ(cut, 2U) << "one finding for the events and one for the sub-tracks";
        EXPECT_EQ(problems.GetAll().size(), 2U + ClipLimits::kMaxSubTracks) << "the sub-tracks that play are each a finding, those past the limit are not";
    }

    TEST_F(AnimationPlayerComponentTest, EveryMethodIsReflectedAndCallableByName) {
        Load(PlayerNode("A", R"(playOnStart="false")", ClipText(kRampTracks)));
        const IntrusivePtr<SceneNode> node = NodeNamed("A");
        const TypedRef ref = TypedRef::Of(Player(node));
        ASSERT_TRUE(ref);

        for (const StringView name : {"Play", "Stop", "Seek", "SetSpeed", "GetTime", "IsPlaying"}) {
            bool found = false;
            for (const MethodDesc& method : ref.type->methods) {
                if (method.name == name) {
                    found = true;
                    EXPECT_TRUE(method.callable) << String(name).c_str();
                }
            }
            EXPECT_TRUE(found) << String(name).c_str();
        }

        const auto call = [&ref](StringView method, StringView arguments) {
            JsonDeserializer reader;
            EXPECT_TRUE(reader.Load(arguments));
            ResultText writer;
            const auto outcome = CallMethod(ref, method, reader, writer.Serializer());
            EXPECT_TRUE(outcome.has_value()) << String(method).c_str() << ": " << (outcome.has_value() ? String{} : outcome.error().message).c_str();
            return writer.Take();
        };
        EXPECT_EQ(call("IsPlaying", "{}"), R"({"result":false})");
        EXPECT_EQ(call("Play", "{}"), R"({"result":true})");
        EXPECT_EQ(call("IsPlaying", "{}"), R"({"result":true})");
        EXPECT_EQ(call("Seek", R"({"seconds":0.5})"), R"({"result":true})");
        EXPECT_EQ(Probe(node)._speed, 4.0f);
        EXPECT_EQ(call("GetTime", "{}"), R"({"result":0.5})");
        EXPECT_EQ(call("SetSpeed", R"({"speed":2})"), R"({"result":true})");
        EXPECT_EQ(Player(node)._speed, 2.0f);
        EXPECT_EQ(call("SetSpeed", R"({"speed":0})"), R"({"result":false})");
        EXPECT_EQ(call("Stop", "{}"), "{}");
        EXPECT_FALSE(Player(node).IsPlaying());
    }

    TEST_F(AnimationPlayerComponentTest, APlayingComponentAllocatesNothingPerFrame) {
        Load(PlayerNode("A", "", ClipText(kRampTracks, R"(loop="true")")));
        const IntrusivePtr<SceneNode> node = NodeNamed("A");
        Probe(node).recording = false;
        Frames(1);
        ExpectNoAllocations([] { Frames(6); });
    }

    TEST_F(AnimationPlayerComponentTest, AClipStartedWhileEditingWaitsForThePlayAndComesBackWaitingAfterTheStop) {
        // No frame of the edit state advances the tweens (`CoreManager::UpdateGame`), so a clip that starts at attach writes at the first frame of the Play
        Load(PlayerNode("A", "", ClipText(kRampTracks)));
        EngineEnvironment::UseSceneManager(_manager);
        const IntrusivePtr<ClipProbe> probe = NodeNamed("A")->GetComponent<ClipProbe>();
        const IntrusivePtr<AnimationPlayerComponent> player = NodeNamed("A")->GetComponent<AnimationPlayerComponent>();

        PlaySession session;
        session.BeginEditing();
        EXPECT_EQ(probe->_speed, 0.0f);
        EXPECT_TRUE(player->IsPlaying());

        session.Play(true);
        Frames(1);
        EXPECT_EQ(probe->_speed, 2.0f);

        session.Stop();
        EXPECT_EQ(CoreManager::GetTweens().GetActiveCount(), 1U) << "the restored player waits, the old tween is gone";
        EXPECT_EQ(player->GetRefCount(), 1) << "nothing the clip left behind holds the old components";
        EXPECT_EQ(probe->GetRefCount(), 1);

        const IntrusivePtr<SceneNode> restored = NodeNamed("A");
        EXPECT_EQ(Probe(restored)._speed, 0.0f) << "the restored scene is untouched until a Play";
        EXPECT_TRUE(Player(restored).IsPlaying());
        EXPECT_EQ(Player(restored).GetTime(), 0.0f);
    }

}  // namespace BECore::Tests
