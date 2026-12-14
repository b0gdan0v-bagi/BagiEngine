// AnimationPlayerComponent, its layers (BECore/Scene/Components): the clips a game starts next to the component's own one, by the name of a
// config, their weights and transitions, and what the component frees when it goes away.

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
#include <BECore/Reflection/TypedRef.h>
#include <BECore/Reflection/XmlDeserializer.h>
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

        // Frame and key times are powers of two, so the sums and the interpolated numbers are exact
        constexpr float kFrame = 0.25f;

        String RampClip(float to, const char* attributes = "") {
            return Format(R"(<Clip {}><tracks><track path="component/ClipProbe/speed" kind="Float"><keys><key time="0" value="0"/><key time="1" value="{}"/></keys></track></tracks></Clip>)",
                          attributes, to);
        }

        // The component's own clip: speed from 0 to 8 in one second
        constexpr const char* kOwnClip =
            R"(<clip><tracks><track path="component/ClipProbe/speed" kind="Float"><keys><key time="0" value="0"/><key time="1" value="8"/></keys></track></tracks></clip>)";

        String PlayerNode(StringView name, StringView body = {}) {
            return Format(R"(<node name="{}"><components><component type="ClipProbe"/><component type="AnimationPlayerComponent" playOnStart="false">{}</component></components></node>)", name, body);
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

    class AnimationPlayerLayersTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            _folder = TestTempDirectory("player_layers");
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
        void ProvideClips(const Vector<Pair<String, String>>& clips) {
            for (const auto& [name, text] : clips) {
                WriteFile(_folder / Format("{}.xml", name), text);
            }
            ASSERT_TRUE(_fileSystem.Mount(MountPoints::config, _folder));
            _mine = MakeUnique<ConfigManager>(_fileSystem);
            _mine->Initialize();
            _original = EngineEnvironment::UseConfigManager(std::move(_mine));
        }

        /// A node `A` with a probe and a player that does not play on start (`own` is the component's own clip, when given)
        void LoadPlayer(StringView own = {}) {
            XmlDeserializer reader;
            ASSERT_TRUE(reader.LoadFromString(Format(R"(<SceneManager><scenes><scene type="Scene" name="Main"><nodes>{}</nodes></scene></scenes></SceneManager>)", PlayerNode("A", own))));
            _manager = New<SceneManager>();
            _manager->Deserialize(reader);
            ASSERT_FALSE(reader.HasErrors());
            _manager->Initialize();
            _node = Require(_manager->GetSceneByName("Main"_intern)).GetRootNode().GetChildren().front();
        }

        AnimationPlayerComponent& Player() {
            return Require(_node->GetComponent<AnimationPlayerComponent>());
        }

        ClipProbe& Probe() {
            return Require(_node->GetComponent<ClipProbe>());
        }

        static void Frames(int count) {
            for (int frame = 0; frame < count; ++frame) {
                CoreManager::GetTweens().Advance(kFrame);
            }
        }

        static PoolString Name(StringView name) {
            return PoolString::Intern(name);
        }

        Path _folder;
        FileSystem _fileSystem;
        UniquePtr<ConfigManager> _mine;
        UniquePtr<ConfigManager> _original;
        IntrusivePtr<SceneManager> _manager;
        IntrusivePtr<SceneNode> _node;
    };

    TEST_F(AnimationPlayerLayersTest, TwoLayersWriteTheirWeightedMeanAndEachAloneWritesItsOwn) {
        ProvideClips({{"Slow", RampClip(4.0f)}, {"Fast", RampClip(8.0f)}});
        LoadPlayer();
        ASSERT_TRUE(Player().PlayLayer(Name("Slow"), 0.5f));
        ASSERT_TRUE(Player().PlayLayer(Name("Fast"), 0.5f));
        Frames(1);
        EXPECT_EQ(Probe()._speed, 1.5f) << "(1 + 2) / 2";
        Frames(1);
        EXPECT_EQ(Probe()._speed, 3.0f);

        ASSERT_TRUE(Player().SetLayerWeight(Name("Slow"), 0.0f));
        EXPECT_EQ(Probe()._speed, 4.0f) << "Fast alone, written at once from the stored value";
        ASSERT_TRUE(Player().SetLayerWeight(Name("Fast"), 0.0f));
        EXPECT_EQ(Probe()._speed, 4.0f) << "no layer counts: the field keeps its value";
        ASSERT_TRUE(Player().SetLayerWeight(Name("Slow"), 1.0f));
        EXPECT_EQ(Probe()._speed, 2.0f);
    }

    TEST_F(AnimationPlayerLayersTest, TheWeightOfALayerIsReadAndSetByName) {
        ProvideClips({{"Slow", RampClip(4.0f)}});
        LoadPlayer(kOwnClip);
        EXPECT_EQ(Player().GetLayerWeight(Name("Slow")), 0.0f) << "a layer that is not there";
        EXPECT_FALSE(Player().SetLayerWeight(Name("Slow"), 0.5f));
        ASSERT_TRUE(Player().PlayLayer(Name("Slow"), 0.25f));
        EXPECT_EQ(Player().GetLayerWeight(Name("Slow")), 0.25f);
        ASSERT_TRUE(Player().SetLayerWeight(Name("Slow"), 0.75f));
        EXPECT_EQ(Player().GetLayerWeight(Name("Slow")), 0.75f);

        for (const float bad : {-0.5f, 1.5f, std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity()}) {
            EXPECT_FALSE(Player().SetLayerWeight(Name("Slow"), bad)) << bad;
        }
        EXPECT_EQ(Player().GetLayerWeight(Name("Slow")), 0.75f);

        ASSERT_TRUE(Player().PlayLayer(Name(""), 0.5f)) << "the empty name is the component's own clip";
        EXPECT_EQ(Player().GetLayerWeight(Name("")), 0.5f);
    }

    TEST_F(AnimationPlayerLayersTest, FadeLayerMovesTheWeightLinearlyAndEndsOnTheTarget) {
        ProvideClips({{"Slow", RampClip(4.0f)}, {"Fast", RampClip(8.0f)}});
        LoadPlayer();
        ASSERT_TRUE(Player().PlayLayer(Name("Slow"), 1.0f));
        ASSERT_TRUE(Player().PlayLayer(Name("Fast"), 1.0f));
        ASSERT_TRUE(Player().FadeLayer(Name("Slow"), 0.0f, 1.0f));
        EXPECT_FALSE(Player().FadeLayer(Name("Nothing"), 0.0f, 1.0f));
        EXPECT_FALSE(Player().FadeLayer(Name("Slow"), 2.0f, 1.0f)) << "a target outside 0..1";

        for (const float expected : {0.75f, 0.5f, 0.25f, 0.0f}) {
            Frames(1);
            EXPECT_EQ(Player().GetLayerWeight(Name("Slow")), expected);
        }
        EXPECT_EQ(Probe()._speed, 8.0f) << "Slow no longer counts";
    }

    TEST_F(AnimationPlayerLayersTest, ACrossFadeFromTheOwnClipToANamedOneBlendsExactlyAndLeavesTheNewLayer) {
        ProvideClips({{"Slow", RampClip(4.0f)}});
        LoadPlayer(kOwnClip);
        ASSERT_TRUE(Player().Play());
        Frames(1);
        ASSERT_EQ(Probe()._speed, 2.0f);

        ASSERT_TRUE(Player().CrossFade(Name("Slow"), 1.0f));
        Frames(1);
        EXPECT_EQ(Probe()._speed, 3.25f) << "4 * 0.75 + 1 * 0.25";
        EXPECT_EQ(Player().GetTime(), kFrame) << "GetTime is the new layer's, not the old one's";
        ASSERT_TRUE(Player().Seek(0.5f));
        EXPECT_EQ(Probe()._speed, 3.5f) << "the seek is the new layer's: 4 * 0.75 + 2 * 0.25";
        EXPECT_EQ(Player().GetTime(), 0.5f);

        Frames(1);
        EXPECT_EQ(Probe()._speed, 4.5f) << "6 * 0.5 + 3 * 0.5: the seek moved the new layer ahead";
        Frames(3);
        EXPECT_EQ(Probe()._speed, 4.0f) << "the incoming clip's exact end";
        EXPECT_EQ(Player().GetLayerWeight(Name("Slow")), 1.0f);
        EXPECT_EQ(Player().GetLayerWeight(Name("")), 0.0f) << "the old layer is gone";
        EXPECT_EQ(CoreManager::GetTweens().GetActiveCount(), 0U);
    }

    TEST_F(AnimationPlayerLayersTest, StopLayerLeavesTheBlendOfTheOthersAndTheLastKeepsTheValue) {
        ProvideClips({{"Slow", RampClip(4.0f)}, {"Fast", RampClip(8.0f)}});
        LoadPlayer();
        ASSERT_TRUE(Player().PlayLayer(Name("Slow"), 0.5f));
        ASSERT_TRUE(Player().PlayLayer(Name("Fast"), 0.5f));
        Frames(2);
        ASSERT_EQ(Probe()._speed, 3.0f);

        EXPECT_TRUE(Player().StopLayer(Name("Fast")));
        EXPECT_EQ(Probe()._speed, 2.0f) << "Slow alone";
        EXPECT_FALSE(Player().StopLayer(Name("Fast")));
        EXPECT_EQ(Player().GetLayerWeight(Name("Fast")), 0.0f);
        EXPECT_TRUE(Player().StopLayer(Name("Slow")));
        EXPECT_EQ(Probe()._speed, 2.0f) << "no layer is left: the field keeps its value";
        EXPECT_FALSE(Player().IsPlaying());
        EXPECT_EQ(CoreManager::GetTweens().GetActiveCount(), 0U);
    }

    TEST_F(AnimationPlayerLayersTest, StopRemovesEveryLayerAndLeavesTheFieldsAndPlayStartsAgain) {
        ProvideClips({{"Slow", RampClip(4.0f)}});
        LoadPlayer(kOwnClip);
        ASSERT_TRUE(Player().Play());
        ASSERT_TRUE(Player().PlayLayer(Name("Slow"), 0.5f));
        Frames(2);
        EXPECT_TRUE(Player().IsPlaying());
        const float value = Probe()._speed;

        Player().Stop();
        EXPECT_FALSE(Player().IsPlaying());
        EXPECT_FALSE(Player().Seek(0.0f));
        EXPECT_EQ(Player().GetTime(), 0.0f);
        EXPECT_EQ(Player().GetLayerWeight(Name("Slow")), 0.0f);
        EXPECT_EQ(Player().GetLayerWeight(Name("")), 0.0f);
        EXPECT_EQ(CoreManager::GetTweens().GetActiveCount(), 0U);
        Frames(1);
        EXPECT_EQ(Probe()._speed, value);

        ASSERT_TRUE(Player().Play());
        Frames(1);
        EXPECT_EQ(Probe()._speed, 2.0f);
    }

    TEST_F(AnimationPlayerLayersTest, ALayerOfANameThatPlaysIsReplacedAndPlayLeavesTheOthersAlone) {
        ProvideClips({{"Slow", RampClip(4.0f)}});
        LoadPlayer(kOwnClip);
        ASSERT_TRUE(Player().PlayLayer(Name("Slow"), 1.0f));
        Frames(2);
        EXPECT_EQ(CoreManager::GetTweens().GetActiveCount(), 1U);
        ASSERT_TRUE(Player().PlayLayer(Name("Slow"), 1.0f));
        EXPECT_EQ(CoreManager::GetTweens().GetActiveCount(), 1U) << "one tween live";
        Frames(1);
        EXPECT_EQ(Probe()._speed, 1.0f) << "from the start again";

        Frames(1);
        ASSERT_TRUE(Player().Play());
        EXPECT_EQ(CoreManager::GetTweens().GetActiveCount(), 2U);
        Frames(1);
        EXPECT_EQ(Player().GetLayerWeight(Name("Slow")), 1.0f) << "Play did not touch the layer's weight";
        EXPECT_EQ(Probe()._speed, 2.5f) << "(3 + 2) / 2";
    }

    TEST_F(AnimationPlayerLayersTest, AFailedStartIsOneLoggedErrorThatNamesTheNodeAndStartsNothing) {
        ProvideClips({{"Broken", R"(<Clip repat="3"><tracks/></Clip>)"}, {"Slow", RampClip(4.0f)}});
        LoadPlayer();
        const LogRecorder log;
        EXPECT_FALSE(Player().PlayLayer(Name("NoSuchClip"), 1.0f));
        EXPECT_FALSE(Player().PlayLayer(Name("Broken"), 1.0f));
        EXPECT_FALSE(Player().PlayLayer(Name(""), 1.0f)) << "no clip of its own";
        for (const float bad : {-1.0f, 2.0f, std::numeric_limits<float>::quiet_NaN()}) {
            EXPECT_FALSE(Player().PlayLayer(Name("Slow"), bad)) << bad;
            EXPECT_FALSE(Player().CrossFade(Name("NoSuchClip"), 1.0f));
        }
        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Error, {"node 'A'", "NoSuchClip"}), 4U) << "one per call";
        EXPECT_EQ(log.Count(LogLevel::Error, {"node 'A'", "'Broken'", "repat"}), 1U);
        EXPECT_EQ(log.Count(LogLevel::Error, {"node 'A'", "neither a clipName"}), 1U);
        EXPECT_EQ(log.Count(LogLevel::Error, {"node 'A'", "weight", "'Slow'"}), 3U);
        EXPECT_EQ(CoreManager::GetTweens().GetActiveCount(), 0U);
        EXPECT_FALSE(Player().IsPlaying());
    }

    TEST_F(AnimationPlayerLayersTest, TheNinthLayerIsRefusedWithOneLoggedErrorAndAReplacementStillWorks) {
        Vector<Pair<String, String>> clips;
        for (size_t index = 0; index <= ClipMixer::kMaxLayers; ++index) {
            clips.emplace_back(Format("L{}", index), RampClip(4.0f));
        }
        ProvideClips(clips);
        LoadPlayer();
        for (size_t index = 0; index < ClipMixer::kMaxLayers; ++index) {
            ASSERT_TRUE(Player().PlayLayer(Name(Format("L{}", index)), 0.25f)) << index;
        }
        const LogRecorder log;
        const String extra = Format("L{}", ClipMixer::kMaxLayers);
        EXPECT_FALSE(Player().PlayLayer(Name(extra), 0.25f));
        EXPECT_FALSE(Player().CrossFade(Name(extra), 1.0f));
        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Error, {"node 'A'", extra.c_str()}), 2U);
        EXPECT_EQ(CoreManager::GetTweens().GetActiveCount(), ClipMixer::kMaxLayers);

        EXPECT_TRUE(Player().PlayLayer(Name("L0"), 0.5f)) << "a replacement is not a new layer";
        EXPECT_EQ(Player().GetLayerWeight(Name("L0")), 0.5f);
        EXPECT_TRUE(Player().StopLayer(Name("L1")));
        EXPECT_TRUE(Player().PlayLayer(Name(extra), 0.25f)) << "a place was freed";
    }

    TEST_F(AnimationPlayerLayersTest, SetSpeedReachesEveryLayerAndLayersStartedLater) {
        ProvideClips({{"Slow", RampClip(4.0f)}, {"Fast", RampClip(8.0f)}});
        LoadPlayer();
        ASSERT_TRUE(Player().PlayLayer(Name("Slow"), 0.5f));
        ASSERT_TRUE(Player().PlayLayer(Name("Fast"), 0.5f));
        ASSERT_TRUE(Player().SetSpeed(2.0f));
        Frames(1);
        EXPECT_EQ(Probe()._speed, 3.0f) << "half a second of each clip: (2 + 4) / 2";

        ASSERT_TRUE(Player().StopLayer(Name("Fast")));
        ASSERT_TRUE(Player().PlayLayer(Name("Fast"), 0.5f));
        Frames(1);
        EXPECT_EQ(Probe()._speed, 4.0f) << "(Slow at its full 4 + Fast at 4) / 2";
    }

    TEST_F(AnimationPlayerLayersTest, EveryLayerMethodIsReflectedAndCallableByNameWithAPoolStringArgument) {
        ProvideClips({{"Slow", RampClip(4.0f)}, {"Fast", RampClip(8.0f)}});
        LoadPlayer();
        const TypedRef ref = TypedRef::Of(Player());
        ASSERT_TRUE(ref);
        for (const StringView name : {"PlayLayer", "SetLayerWeight", "FadeLayer", "StopLayer", "GetLayerWeight", "CrossFade"}) {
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
        EXPECT_EQ(call("PlayLayer", R"({"name":"Slow","weight":0.5})"), R"({"result":true})");
        EXPECT_EQ(call("GetLayerWeight", R"({"name":"Slow"})"), R"({"result":0.5})");
        EXPECT_EQ(call("SetLayerWeight", R"({"name":"Slow","weight":0.25})"), R"({"result":true})");
        EXPECT_EQ(call("SetLayerWeight", R"({"name":"Nothing","weight":0.25})"), R"({"result":false})");
        EXPECT_EQ(call("FadeLayer", R"({"name":"Slow","weight":1,"seconds":1})"), R"({"result":true})");
        EXPECT_EQ(call("CrossFade", R"({"name":"Fast","seconds":1})"), R"({"result":true})");
        EXPECT_EQ(call("StopLayer", R"({"name":"Slow"})"), R"({"result":true})");
        EXPECT_EQ(call("StopLayer", R"({"name":"Slow"})"), R"({"result":false})");
    }

    TEST_F(AnimationPlayerLayersTest, ALayerThatNamesThePlayersOwnNodeIsFreedWhenTheNodeOrTheComponentGoes) {
        // Both tracks write fields of the player's own node, among them the player: the layer's setters hold the component that holds the mixer
        const String self =
            R"(<Clip><tracks><track path="component/ClipProbe/speed" kind="Float"><keys><key time="0" value="0"/><key time="1" value="8"/></keys></track><track path="component/AnimationPlayerComponent/playOnStart" kind="Bool"><keys><key time="0" on="true"/></keys></track></tracks></Clip>)";
        ProvideClips({{"Self", self}});
        XmlDeserializer reader;
        ASSERT_TRUE(reader.LoadFromString(Format(R"(<SceneManager><scenes><scene type="Scene" name="Main"><nodes>{}{}{}</nodes></scene></scenes></SceneManager>)", PlayerNode("Removed"),
                                                 PlayerNode("Stripped"), PlayerNode("Kept"))));
        _manager = New<SceneManager>();
        _manager->Deserialize(reader);
        ASSERT_FALSE(reader.HasErrors());
        _manager->Initialize();

        Scene& scene = Require(_manager->GetSceneByName("Main"_intern));
        IntrusivePtr<SceneNode> removed = scene.GetRootNode().GetChildren()[0];
        IntrusivePtr<SceneNode> stripped = scene.GetRootNode().GetChildren()[1];
        IntrusivePtr<SceneNode> kept = scene.GetRootNode().GetChildren()[2];
        const IntrusivePtr<AnimationPlayerComponent> removedPlayer = removed->GetComponent<AnimationPlayerComponent>();
        const IntrusivePtr<AnimationPlayerComponent> strippedPlayer = stripped->GetComponent<AnimationPlayerComponent>();
        const IntrusivePtr<AnimationPlayerComponent> keptPlayer = kept->GetComponent<AnimationPlayerComponent>();
        const IntrusivePtr<ClipProbe> removedProbe = removed->GetComponent<ClipProbe>();
        const IntrusivePtr<ClipProbe> keptProbe = kept->GetComponent<ClipProbe>();
        for (const auto& player : {removedPlayer, strippedPlayer, keptPlayer}) {
            ASSERT_TRUE(player->PlayLayer(Name("Self"), 1.0f));
        }
        Frames(1);
        ASSERT_EQ(removedProbe->_speed, 2.0f);
        ASSERT_EQ(CoreManager::GetTweens().GetActiveCount(), 3U);

        scene.GetRootNode().RemoveChild(removed.Get());
        removed.Reset();
        stripped->RemoveComponent(PoolString::Intern(AnimationPlayerComponent::GetStaticTypeName()));
        EXPECT_EQ(CoreManager::GetTweens().GetActiveCount(), 1U);
        Frames(1);
        EXPECT_EQ(removedProbe->_speed, 2.0f) << "nothing is written after the node was removed";
        EXPECT_EQ(keptProbe->_speed, 4.0f);
        EXPECT_EQ(strippedPlayer->GetRefCount(), 1) << "the clear breaks the cycle of the mixer, its channels and the player";

        stripped.Reset();
        kept.Reset();
        _manager.Reset();
        EXPECT_EQ(CoreManager::GetTweens().GetActiveCount(), 0U);
        EXPECT_EQ(removedPlayer->GetRefCount(), 1) << "a node that was removed";
        EXPECT_EQ(removedProbe->GetRefCount(), 1);
        EXPECT_EQ(keptPlayer->GetRefCount(), 1) << "a scene destroyed while a layer plays";
        EXPECT_EQ(keptProbe->GetRefCount(), 1);
    }

    TEST_F(AnimationPlayerLayersTest, ADisabledComponentRemovesItsLayersAndKeepsTheMixerForTheNextPlay) {
        ProvideClips({{"Slow", RampClip(4.0f)}});
        LoadPlayer(kOwnClip);
        ASSERT_TRUE(Player().PlayLayer(Name("Slow"), 1.0f));
        Frames(1);
        Player().SetEnabled(false);
        EXPECT_FALSE(Player().IsPlaying());
        EXPECT_EQ(CoreManager::GetTweens().GetActiveCount(), 0U);
        Player().SetEnabled(true);
        EXPECT_FALSE(Player().IsPlaying()) << "enabling starts nothing";
        ASSERT_TRUE(Player().PlayLayer(Name("Slow"), 1.0f));
        Frames(1);
        EXPECT_EQ(Probe()._speed, 1.0f);
    }

    TEST_F(AnimationPlayerLayersTest, ALayerStartedWhileEditingWaitsForThePlay) {
        ProvideClips({{"Slow", RampClip(4.0f)}});
        LoadPlayer();
        EngineEnvironment::UseSceneManager(_manager);
        const IntrusivePtr<ClipProbe> probe = _node->GetComponent<ClipProbe>();
        const IntrusivePtr<AnimationPlayerComponent> player = _node->GetComponent<AnimationPlayerComponent>();

        PlaySession session;
        session.BeginEditing();
        ASSERT_TRUE(player->PlayLayer(Name("Slow"), 1.0f));
        EXPECT_EQ(probe->_speed, 0.0f) << "no frame of the edit state advances the tweens";

        session.Play(true);
        Frames(1);
        EXPECT_EQ(probe->_speed, 1.0f);

        _node.Reset();
        session.Stop();
        EXPECT_EQ(CoreManager::GetTweens().GetActiveCount(), 0U);
        EXPECT_EQ(player->GetRefCount(), 1);
        EXPECT_EQ(probe->GetRefCount(), 1);
    }

    TEST_F(AnimationPlayerLayersTest, TwoLayersAndAFadeAllocateNothingPerFrame) {
        ProvideClips({{"Slow", RampClip(4.0f, R"(loop="true")")}, {"Fast", RampClip(8.0f, R"(loop="true")")}});
        LoadPlayer();
        ASSERT_TRUE(Player().PlayLayer(Name("Slow"), 1.0f));
        ASSERT_TRUE(Player().PlayLayer(Name("Fast"), 0.5f));
        ASSERT_TRUE(Player().FadeLayer(Name("Slow"), 0.25f, 100.0f));
        Probe().recording = false;
        Frames(1);
        ExpectNoAllocations([] { Frames(6); });
    }

}  // namespace BECore::Tests
