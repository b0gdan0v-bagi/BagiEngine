// What plays in a scene after a load of a state dump: clips of an animation player, tracks of a skeleton and layers of a 3D animator go on from their
// times (Dump/SceneDump).

#include <BECore/Animation/TweenManager.h>
#include <BECore/Config/ConfigManager.h>
#include <BECore/Dump/AppDump.h>
#include <BECore/Dump/StateDumpFile.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Scene/Components/AnimationPlayerComponent.h>
#include <BECore/Scene/Components/SkeletonComponent.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/Spatial/AnimatorComponent.h>
#include <BECore/SkeletonTest/SkeletonTestData.h>
#include <BECore/Time/FrameDemand.h>
#include <BECore/Time/Time.h>
#include <BECore/UI/UICanvasComponent.h>
#include <Common/MountedFolderTest.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Common/TestFiles.h>
#include <EASTL/algorithm.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr const char* kMount = "test_state_dump_playback";
        constexpr float kStep = 0.25f;  // a power of two, so the times add up exactly

        /// A clip that takes its node's x from 0 to 8 in @p seconds
        String RampClip(const char* element, const char* attributes, float seconds) {
            return Format(R"(<{0} {1}><tracks><track path="component/TransformComponent/x" kind="Float"><keys><key time="0" value="0"/><key time="{2}" value="8"/></keys></track></tracks></{0}>)",
                          element, attributes, seconds);
        }

        String PlayerNode(const char* name, const String& clip) {
            return Format(R"(<node name="{}"><components><component type="TransformComponent"/><component type="AnimationPlayerComponent">{}</component></components></node>)", name, clip);
        }

        /// A bone and no picture, so no sprite and no renderer is needed: `slide` takes the bone along +X in a second
        SkeletonData MakeBone() {
            SkeletonData data;
            data.name = "bone"_intern;
            data.bones.resize(1);
            data.bones[0].name = "root"_intern;
            data.skins.resize(1);
            data.skins[0].name = "default"_intern;
            SkeletonBoneTimeline slide;
            slide.bone = 0;
            slide.translate = {MakeKey(0.0f, 0.0f), MakeKey(1.0f, 40.0f)};
            data.clips.resize(1);
            data.clips[0].name = "slide"_intern;
            data.clips[0].duration = 1.0f;
            data.clips[0].boneTimelines = {slide};
            return data;
        }

        bool HasRow(const Vector<StateDumpUnsaved>& rows, StringView what) {
            return eastl::any_of(rows.begin(), rows.end(), [what](const StateDumpUnsaved& row) { return StringView{row.what.c_str()} == what; });
        }

        /// @p text with the first @p from in it replaced by @p to
        String Replaced(String text, const String& from, const String& to) {
            const size_t at = text.find(from);
            EXPECT_NE(at, String::npos) << from.c_str() << " is not in " << text.c_str();
            if (at != String::npos) {
                text.replace(at, from.size(), to);
            }
            return text;
        }

    }  // namespace

    class StateDumpPlaybackTest : public MountedFolderTest {
    protected:
        StateDumpPlaybackTest() : MountedFolderTest(kMount) {}

        void SetUp() override {
            MountedFolderTest::SetUp();
            CoreManager::GetResourceManager().ClearCache();
            CoreManager::GetSceneEditHistory().Clear();
            WriteFile(_dir / "bone.skeleton.xml", SaveSkeletonXml(MakeBone()));
            const Vector<uint8_t> sample = ReadFileBytes(Path(__FILE__).Parent() / "ModelData" / "sample_rig.glb");
            ASSERT_FALSE(sample.empty());
            WriteFile(_dir / "sample_rig.glb", StringView(reinterpret_cast<const char*>(sample.data()), sample.size()));
        }

        void TearDown() override {
            _session.Reset();
            EngineEnvironment::UseSceneManager({});
            _manager.Reset();
            CoreManager::GetTweens().Clear();
            CoreManager::GetSceneEditHistory().Clear();
            CoreManager::GetResourceManager().ClearCache();
            CoreManager::GetTime().Reset();
            CoreManager::GetFrameDemand().Reset();
            if (_original) {
                _mine = EngineEnvironment::UseConfigManager(std::move(_original));
                _mine.reset();
            }
            MountedFolderTest::TearDown();
        }

        /// The clip configs of the case, by stem; the engine's config manager is this one until the case ends
        void ProvideClips(std::initializer_list<Pair<StringView, String>> clips) {
            for (const auto& [name, text] : clips) {
                WriteFile(_dir / Format("{}.xml", name), text);
            }
            ASSERT_TRUE(_fileSystem.Mount(MountPoints::config, _dir));
            _mine = MakeUnique<ConfigManager>(_fileSystem);
            _mine->Initialize();
            _original = EngineEnvironment::UseConfigManager(std::move(_mine));
        }

        void LoadScene(const String& nodes) {
            const String xml = Format(R"(<SceneManager><scenes><scene type="Scene" name="Main"><nodes>{}</nodes></scene></scenes></SceneManager>)", nodes);
            XmlDeserializer deserializer;
            ASSERT_TRUE(deserializer.LoadFromString(xml.c_str()));
            _manager = New<SceneManager>();
            _manager->Deserialize(deserializer);
            ASSERT_FALSE(deserializer.HasErrors());
            _manager->Initialize();
            EngineEnvironment::UseSceneManager(_manager);
        }

        void Step(int frames = 1) {
            for (int i = 0; i < frames; ++i) {
                CoreManager::GetTime().Advance(kStep);
                CoreManager::GetTweens().Advance(kStep);
                _manager->UpdateAll();
            }
        }

        StateDump Capture() {
            return CaptureStateDump("TestApp", *_manager);
        }

        String Dump() {
            const auto text = SerializeStateDump(Capture());
            EXPECT_TRUE(text.has_value());
            return text.value_or(String{});
        }

        std::expected<Vector<StateDumpUnsaved>, StateDumpError> TryLoad(const String& text) {
            const auto dump = ParseStateDump({reinterpret_cast<const uint8_t*>(text.data()), text.size()}, "TestApp");
            if (!dump) {
                return std::unexpected(dump.error());
            }
            return LoadStateDump(*dump, _session);
        }

        void Load(const String& text) {
            const auto loaded = TryLoad(text);
            ASSERT_TRUE(loaded.has_value()) << loaded.error().detail.c_str();
        }

        /// Dump, @p steps, dump, load the first, the same steps: the last two dumps are one text
        void ExpectTheSameAfterALoad(int steps) {
            const String first = Dump();
            Step(steps);
            const String second = Dump();
            EXPECT_NE(second, first);

            Load(first);
            Step(steps);

            EXPECT_EQ(Dump(), second);
        }

        /// "Hero": a model whose base plays `bend` (1 s) and whose layer "upper" plays `sway` (2 s), both looping
        void LoadAnimatedHero() {
            LoadScene(Format(R"(<node name="Hero"><components><component type="TransformComponent"/><component type="AnimatorComponent" clip="bend">
  <layers><item name="upper" clip="sway"/></layers></component><component type="ModelRendererComponent" model="{}/sample_rig.glb"/></components></node>)",
                             kMount));
        }

        AnimatorComponent& Animator(const char* name) {
            return Require(Node(name).GetComponent<AnimatorComponent>());
        }

        SceneNode& Node(const char* name) {
            SceneNode* node = FindNodeBelow(Require(_manager->GetSceneByName("Main"_intern)).GetRootNode(), name);
            EXPECT_NE(node, nullptr) << name;
            return Require(node);
        }

        float X(const char* name) {
            return Require(Node(name).GetComponent<TransformComponent>()).GetPosition2D().x;
        }

        AnimationPlayerComponent& Player(const char* name) {
            return Require(Node(name).GetComponent<AnimationPlayerComponent>());
        }

        SkeletonComponent& Skeleton(const char* name) {
            return Require(Node(name).GetComponent<SkeletonComponent>());
        }

        PlaySession _session;
        IntrusivePtr<SceneManager> _manager;
        FileSystem _fileSystem;
        UniquePtr<ConfigManager> _mine;
        UniquePtr<ConfigManager> _original;
    };

    TEST_F(StateDumpPlaybackTest, AClipThatRunsAndALoopingOneGoOnFromTheirTimes) {
        LoadScene(PlayerNode("Once", RampClip("clip", "", 4.0f)) + PlayerNode("Loop", RampClip("clip", R"(loop="true")", 1.0f)));
        Step(6);
        ASSERT_FLOAT_EQ(X("Once"), 3.0f);
        ASSERT_FLOAT_EQ(X("Loop"), 4.0f);
        EXPECT_FALSE(HasRow(Capture().unsaved, "tweens")) << "both are started again";

        ExpectTheSameAfterALoad(3);

        EXPECT_FLOAT_EQ(X("Once"), 4.5f);
        EXPECT_FLOAT_EQ(Player("Once").GetTime(), 2.25f);
    }

    TEST_F(StateDumpPlaybackTest, WhatWasWrittenAfterAClipFinishedStays) {
        LoadScene(PlayerNode("Once", RampClip("clip", "", 0.5f)));
        Step(4);
        Require(Node("Once").GetComponent<TransformComponent>()).SetPosition2D(Vec2(50.0f, 0.0f));
        const String dumped = Dump();

        Load(dumped);
        Step(2);

        EXPECT_FLOAT_EQ(X("Once"), 50.0f);
        EXPECT_FLOAT_EQ(Player("Once").GetTime(), 0.5f);
        EXPECT_FALSE(Player("Once").IsPlaying());
    }

    TEST_F(StateDumpPlaybackTest, APlayerThatWasStoppedStaysStopped) {
        LoadScene(PlayerNode("Once", RampClip("clip", "", 4.0f)));
        Step(2);
        Player("Once").Stop();
        const String dumped = Dump();

        Load(dumped);
        Step(2);

        EXPECT_FALSE(Player("Once").IsPlaying()) << "playOnStart does not count after a load";
        EXPECT_FLOAT_EQ(X("Once"), 1.0f);
    }

    TEST_F(StateDumpPlaybackTest, LayersComeBackWithTheirWeightsAndAFadeThatRunsIsARow) {
        ProvideClips({{"DumpFar", RampClip("Clip", "", 2.0f)}});
        LoadScene(PlayerNode("Mixed", RampClip("clip", "", 4.0f)));
        Step(2);
        ASSERT_TRUE(Player("Mixed").PlayLayer("DumpFar"_intern, 0.5f));
        Step();
        ExpectTheSameAfterALoad(2);
        EXPECT_FLOAT_EQ(Player("Mixed").GetLayerWeight("DumpFar"_intern), 0.5f);
        EXPECT_FLOAT_EQ(Player("Mixed").GetTime(), 1.25f) << "the own clip is still the primary layer";

        ASSERT_TRUE(Player("Mixed").FadeLayer("DumpFar"_intern, 1.0f, 2.0f));
        Step();

        const StateDump fading = Capture();
        EXPECT_TRUE(HasRow(fading.unsaved, "the weight fade of a clip layer (AnimationPlayerComponent on 'Main/Mixed')"));
        EXPECT_TRUE(HasRow(fading.unsaved, "tweens")) << "the fade is not started again";
    }

    TEST_F(StateDumpPlaybackTest, TheTracksOfASkeletonGoOnFromTheirTimes) {
        LoadScene(Format(R"(<node name="Hero"><components><component type="TransformComponent"/><component type="RectComponent" width="10" height="10"/>
  <component type="SkeletonComponent" skeleton="{}/bone.skeleton.xml" clip="slide"><layers><item name="arm"/></layers></component></components></node>)",
                         kMount));
        Step();
        ASSERT_TRUE(Skeleton("Hero").Play("slide"_intern, {}, "arm"_intern));
        Step();
        const String first = Dump();
        ASSERT_FLOAT_EQ(Skeleton("Hero").GetTime(), 0.5f);
        ASSERT_FLOAT_EQ(Skeleton("Hero").GetTime("arm"_intern), 0.25f);
        Step();
        const String second = Dump();

        Load(first);
        EXPECT_EQ(Dump(), first) << "the times wait for the first update";
        Step();

        EXPECT_EQ(Dump(), second);
        EXPECT_FLOAT_EQ(Skeleton("Hero").GetTime(), 0.75f);
        EXPECT_FLOAT_EQ(Skeleton("Hero").GetTime("arm"_intern), 0.5f);
    }

    TEST_F(StateDumpPlaybackTest, ACrossFadeOfASkeletonTrackIsARow) {
        LoadScene(Format(R"(<node name="Hero"><components><component type="TransformComponent"/><component type="RectComponent" width="10" height="10"/>
  <component type="SkeletonComponent" skeleton="{}/bone.skeleton.xml" clip="slide"/></components></node>)",
                         kMount));
        Step();
        const String row = "the cross-fade of a skeleton track (SkeletonComponent on 'Main/Hero')";
        EXPECT_FALSE(HasRow(Capture().unsaved, row.c_str()));

        ASSERT_TRUE(Skeleton("Hero").Stop({}, 1.0f));
        Step();

        EXPECT_TRUE(HasRow(Capture().unsaved, row.c_str()));
    }

    TEST_F(StateDumpPlaybackTest, ATimeNoLoadCanTakeRefusesTheDump) {
        LoadScene(PlayerNode("Once", RampClip("clip", "", 4.0f)));
        Step();
        const String dumped = Dump();

        for (const auto& [from, to] : {Pair{String("time=\"0.25\""), String("time=\"-1\"")}, Pair{String("time=\"0.25\""), String("time=\"1e30\"")},
                                       Pair{String("weight=\"1\""), String("weight=\"2\"")}, Pair{String("<layer "), String("<layer name=\"\" weight=\"1\" time=\"0\" primary=\"false\"/><layer ")}}) {
            const auto loaded = TryLoad(Replaced(dumped, from, to));

            ASSERT_FALSE(loaded.has_value()) << to.c_str();
            EXPECT_EQ(loaded.error().kind, StateDumpErrorKind::Invalid);
        }
    }

    TEST_F(StateDumpPlaybackTest, TheLayersOfAnAnimatorGoOnFromTheirTimes) {
        LoadAnimatedHero();
        Step();
        ASSERT_TRUE(Animator("Hero").Play("sway"_intern, {.fade = 0.0f, .restart = true}, "upper"_intern));
        Step();
        const String first = Dump();
        ASSERT_FLOAT_EQ(Animator("Hero").GetTime(), 0.5f);
        ASSERT_FLOAT_EQ(Animator("Hero").GetTime("upper"_intern), 0.25f);
        Step();
        const String second = Dump();

        Load(first);
        EXPECT_EQ(Dump(), first) << "the times wait for the first update";
        Step();

        EXPECT_EQ(Dump(), second);
        EXPECT_FLOAT_EQ(Animator("Hero").GetTime(), 0.75f);
        EXPECT_FLOAT_EQ(Animator("Hero").GetTime("upper"_intern), 0.5f);
    }

    TEST_F(StateDumpPlaybackTest, APlayBeforeTheFirstUpdateWinsOverTheKeptTimeOfItsLayer) {
        LoadAnimatedHero();
        Step(2);
        const String dumped = Dump();

        Load(dumped);
        ASSERT_TRUE(Animator("Hero").Play("bend"_intern));
        Step();

        EXPECT_FLOAT_EQ(Animator("Hero").GetTime(), 0.25f);
        EXPECT_FLOAT_EQ(Animator("Hero").GetTime("upper"_intern), 0.75f) << "the other layer still has its time";
    }

    TEST_F(StateDumpPlaybackTest, ACrossFadeOfAnAnimatorLayerIsARow) {
        LoadAnimatedHero();
        Step();
        const String row = "the cross-fade of an animator layer (AnimatorComponent on 'Main/Hero')";
        EXPECT_FALSE(HasRow(Capture().unsaved, row.c_str()));

        ASSERT_TRUE(Animator("Hero").Stop("upper"_intern, 1.0f));
        Step();

        EXPECT_TRUE(HasRow(Capture().unsaved, row.c_str()));
    }

    TEST_F(StateDumpPlaybackTest, AnAnimatorTimeNoLoadCanTakeRefusesTheDump) {
        LoadAnimatedHero();
        Step();
        const String dumped = Dump();

        for (const char* time : {"time=\"-1\"", "time=\"nan\"", "time=\"inf\""}) {
            const auto loaded = TryLoad(Replaced(dumped, "time=\"0.25\"", time));

            ASSERT_FALSE(loaded.has_value()) << time;
            EXPECT_EQ(loaded.error().kind, StateDumpErrorKind::Invalid);
        }
    }

    TEST_F(StateDumpPlaybackTest, ACanvasWithASourceFileIsARowOfItsNode) {
        LoadScene(R"(<node name="Hud"/>)");
        const IntrusivePtr<UICanvasComponent> canvas = New<UICanvasComponent>();
        canvas->_source = "test_state_dump_playback/absent.ui.xml"_intern;
        Node("Hud").AddComponent(canvas);

        EXPECT_TRUE(HasRow(Capture().unsaved, "the elements of its source file (UICanvasComponent on 'Main/Hud')"));
    }

}  // namespace BECore::Tests
