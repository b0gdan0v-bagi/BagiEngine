#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Renderer/RendererManager.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Scene/ComponentProblems.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/Spatial/AnimatorComponent.h>
#include <BECore/Scene/Spatial/SceneSpatialSystem.h>
#include <BECore/Time/FrameDemand.h>
#include <BECore/Time/Time.h>
#include <Common/AllocCheck.h>
#include <Common/GlbBuilder.h>
#include <Common/LogRecorder.h>
#include <Common/MathTestSupport.h>
#include <Common/MountedFolderTest.h>
#include <Common/Printers.h>
#include <Common/RecordingGpuDevice.h>
#include <Common/RecordingRenderer.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <CoreSDL/ImageFile.h>
#include <Events/EventsByName.h>
#include <cmath>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr float kStep = 0.25f;  // the longest frame of the clock, a power of two
        constexpr float kTolerance = 1e-5f;

        // The sample: `bend` turns the joint `tip` in 1 s, `sway` turns it too and hops the joint `root` up from 1 s on, in 2 s.
        // "Hero" lists its animator before the renderer it drives
        constexpr const char* kScenesXml = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Stage"><nodes>
    <node name="Hero"><components>
      <component type="TransformComponent"/>
      <component type="AnimatorComponent" clip="bend">
        <layers><item name="upper" clip="sway"><joints><item value="tip"/></joints></item></layers>
        <events><item clip="bend" time="0.5" event="half"/><item clip="sway" time="0.25" event="lean"/></events>
      </component>
      <component type="ModelRendererComponent" model="test_animator/sample_rig.glb"/>
    </components></node>
    <node name="Plain"><components>
      <component type="TransformComponent"/>
      <component type="ModelRendererComponent" model="test_animator/sample_rig.glb"/>
      <component type="AnimatorComponent" clip="bend" fade="0.5"/>
    </components></node>
  </nodes></scene>
</scenes></SceneManager>)";

        // "walk" takes the only joint 2 units along X in 1 s. "Walker" is scaled by 2 and turned a quarter about Y
        constexpr const char* kWalkersXml = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Stage"><nodes>
    <node name="Walker"><components>
      <component type="TransformComponent" scaleX="2" scaleY="2" scaleZ="2"><rotation x="0" y="0.70710678" z="0" w="0.70710678"/></component>
      <component type="ModelRendererComponent" model="test_animator/walker.glb"/>
      <component type="AnimatorComponent" clip="walk" rootMotion="true"/>
    </components></node>
    <node name="Treadmill"><components>
      <component type="TransformComponent"/>
      <component type="ModelRendererComponent" model="test_animator/walker.glb"/>
      <component type="AnimatorComponent" clip="walk"/>
    </components></node>
  </nodes></scene>
</scenes></SceneManager>)";

        Vector<uint8_t> MakeWalker() {
            GlbBuilder builder;
            builder.Accessor<float>("SCALAR", {0.0f, 1.0f});
            builder.Accessor<float>("VEC3", {0.0f, 0.0f, 0.0f, 2.0f, 0.0f, 0.0f});
            return builder.Build(R"("nodes":[{"name":"hips"}],"skins":[{"joints":[0]}],)"
                                 R"("animations":[{"name":"walk","samplers":[{"input":0,"output":1}],"channels":[{"sampler":0,"target":{"node":0,"path":"translation"}}]}])");
        }

        void ExpectSameRotation(const Quat& actual, const Quat& expected) {
            EXPECT_NEAR(std::abs(Dot(actual, expected)), 1.0f, kTolerance);
        }

        AnimatorEvent MakeEvent(PoolString clip, float time, PoolString name) {
            AnimatorEvent event;
            event.clip = clip;
            event.time = time;
            event.event = name;
            return event;
        }

        struct Received {
            SceneNode* node = nullptr;
            PoolString event;
            PoolString clip;
            PoolString layer;
        };

        class ClipEventRecorder : public SubscriptionHolder {
        public:
            ClipEventRecorder() {
                Subscribe<AnimationEvents::AnimationClipEvent, &ClipEventRecorder::OnClipEvent>(this);
            }

            [[nodiscard]] size_t Count(PoolString event) const {
                size_t count = 0;
                for (const Received& received : events) {
                    count += received.event == event ? 1 : 0;
                }
                return count;
            }

            Vector<Received> events;
            MoveOnlyFunction<void(const AnimationEvents::AnimationClipEvent&)> then;

        private:
            void OnClipEvent(const AnimationEvents::AnimationClipEvent& e) {
                events.push_back({.node = e.node, .event = e.event, .clip = e.clip, .layer = e.layer});
                if (then) {
                    then(e);
                }
            }
        };

    }  // namespace

    class AnimatorComponentTest : public MountedFolderTest {
    protected:
        AnimatorComponentTest() : MountedFolderTest("test_animator") {}

        void SetUp() override {
            MountedFolderTest::SetUp();
            CoreManager::GetResourceManager().ClearCache();
            const Vector<uint8_t> sample = ReadFileBytes(Path(__FILE__).Parent() / "ModelData" / "sample_rig.glb");
            // Without the sample no model loads and every case would read through a null resource: stop before the case body
            ASSERT_FALSE(sample.empty());
            WriteBytes("sample_rig.glb", sample);
            WriteBytes("walker.glb", MakeWalker());
        }

        void TearDown() override {
            _manager.Reset();
            CoreManager::GetRendererManager().SetRenderer({});
            CoreManager::GetResourceManager().ClearCache();
            CoreManager::GetTime().Reset();
            CoreManager::GetFrameDemand().Reset();
            MountedFolderTest::TearDown();
        }

        void WriteBytes(const char* name, const Vector<uint8_t>& bytes) {
            WriteFile(_dir / name, StringView(reinterpret_cast<const char*>(bytes.data()), bytes.size()));
        }

        void Load(const char* xml) {
            XmlDeserializer deserializer;
            ASSERT_TRUE(deserializer.LoadFromString(xml));
            _manager = LoadTestScenes(deserializer);
            ASSERT_FALSE(deserializer.HasErrors());
            _manager->Initialize();
        }

        void Step(int frames = 1) {
            for (int i = 0; i < frames; ++i) {
                CoreManager::GetTime().Advance(kStep);
                _manager->UpdateAll();
            }
        }

        Scene& GetScene() const {
            return *_manager->GetSceneByName("Stage"_intern);
        }

        SceneNode& Node(StringView name) const {
            return Require(FindNodeBelow(GetScene().GetRootNode(), name));
        }

        AnimatorComponent& Animator(StringView name) const {
            return Require(Node(name).GetComponent<AnimatorComponent>().Get());
        }

        ModelRendererComponent& Renderer(StringView name) const {
            return Require(Node(name).GetComponent<ModelRendererComponent>().Get());
        }

        const ModelData& ModelOf(StringView name) const {
            const ModelResource* model = Renderer(name).GetModel().Get();
            return Require(model != nullptr ? &model->GetData() : nullptr);
        }

        /// The transform the renderer of @p name shows for the node @p joint of its model
        ModelTransform Shown(StringView name, PoolString joint) const {
            return At(Renderer(name).GetPose().locals, Require(FindNode(ModelOf(name), joint)));
        }

        /// The transform of @p joint as the clip @p clip of the model of @p name has it at @p time
        ModelTransform Sampled(StringView name, PoolString clip, PoolString joint, float time) const {
            const ModelData& model = ModelOf(name);
            const Optional<uint32_t> node = FindNode(model, joint);
            const Optional<uint32_t> found = FindClip(model, clip);
            if (!node || !found) {
                ADD_FAILURE() << "no joint or clip in the model of " << String(name).c_str();
                return {};
            }
            return SampleNode(model, At(model.clips, *found), *node, time);
        }

        IntrusivePtr<SceneManager> _manager;
    };

    TEST_F(AnimatorComponentTest, ContentPlaysAClipWithAMaskedLayerByGameTime) {
        ASSERT_NO_FATAL_FAILURE(Load(kScenesXml));

        Step(5);

        // The base wrapped; the layer shows only the joint of its mask, so the hop of `root` stays out
        ExpectSameRotation(Shown("Plain", "tip"_intern).rotation, Sampled("Plain", "bend"_intern, "tip"_intern, 0.25f).rotation);
        ExpectSameRotation(Shown("Hero", "tip"_intern).rotation, Sampled("Hero", "sway"_intern, "tip"_intern, 1.25f).rotation);
        ExpectVecNear(Shown("Hero", "root"_intern).translation, {});

        const Quat held = Shown("Hero", "tip"_intern).rotation;
        CoreManager::GetTime().Hold();
        _manager->UpdateAll();
        EXPECT_EQ(Shown("Hero", "tip"_intern).rotation, held) << "a paused frame";
        EXPECT_FLOAT_EQ(Animator("Hero").GetTime(), 0.25f);

        ASSERT_TRUE(Animator("Hero").SetLayerWeight("upper"_intern, 0.0f));
        _manager->UpdateAll();
        ExpectSameRotation(Shown("Hero", "tip"_intern).rotation, Sampled("Hero", "bend"_intern, "tip"_intern, 0.25f).rotation);
    }

    TEST_F(AnimatorComponentTest, ACallAndAWriteOfTheClipCrossFade) {
        ASSERT_NO_FATAL_FAILURE(Load(kScenesXml));
        AnimatorComponent& animator = Animator("Plain");
        Step();

        ASSERT_TRUE(animator.Play("sway"_intern));
        Step();

        EXPECT_EQ(animator._clip, "sway"_intern);
        const Quat from = Sampled("Plain", "bend"_intern, "tip"_intern, 0.5f).rotation;
        const Quat to = Sampled("Plain", "sway"_intern, "tip"_intern, 0.25f).rotation;
        ExpectSameRotation(Shown("Plain", "tip"_intern).rotation, Slerp(from, to, 0.5f));

        Step();
        animator._clip = "bend"_intern;
        animator.OnPropertyWritten("clip");
        Step();
        ExpectSameRotation(Shown("Plain", "tip"_intern).rotation,
                           Slerp(Sampled("Plain", "sway"_intern, "tip"_intern, 0.75f).rotation, Sampled("Plain", "bend"_intern, "tip"_intern, 0.25f).rotation, 0.5f));
    }

    TEST_F(AnimatorComponentTest, AOneShotAsksForFramesUntilItEnds) {
        ASSERT_NO_FATAL_FAILURE(Load(kScenesXml));
        FrameDemand& demand = CoreManager::GetFrameDemand();
        demand.Configure({.mode = FramePacingMode::OnDemand});
        Animator("Hero").SetEnabled(false);
        AnimatorComponent& animator = Animator("Plain");
        animator._loop = false;

        const auto framesAsked = [&] {
            const FrameDemand::Clock::time_point now{std::chrono::hours(1)};
            for (int i = 0; i <= FrameDemand::kSettleFrames; ++i) {
                demand.BeginFrame(now);
                CoreManager::GetTime().Advance(0.0625);
                _manager->UpdateAll();
                demand.EndFrame();
            }
            return demand.Plan(now, {}).kind;
        };

        EXPECT_EQ(framesAsked(), FramePlanKind::Frame);
        Step(4);
        EXPECT_TRUE(animator.IsFinished());
        ExpectSameRotation(Shown("Plain", "tip"_intern).rotation, Sampled("Plain", "bend"_intern, "tip"_intern, 1.0f).rotation);
        EXPECT_EQ(framesAsked(), FramePlanKind::Sleep);

        // A held decorative loop neither asks nor moves
        ASSERT_TRUE(animator.Play("bend"_intern, {.fade = 0.0f, .restart = true}));
        animator._frameClass = AnimationFrameClass::DecorativeLoop;
        FramePacingParams params = demand.GetParams();
        params.lowPower = true;
        demand.Configure(params);
        EXPECT_EQ(framesAsked(), FramePlanKind::Sleep);
        EXPECT_FLOAT_EQ(animator.GetTime(), 0.0f);
    }

    TEST_F(AnimatorComponentTest, EventsOfClipsAreSentOnceWithTheirNodeAndLayer) {
        ASSERT_NO_FATAL_FAILURE(Load(kScenesXml));
        ClipEventRecorder recorder;
        // A script or a client of the control API has the name of the event only
        EventSubscriptions byName;
        size_t heardByName = 0;
        ASSERT_TRUE(byName.Subscribe("AnimationClipEvent", [&heardByName](const EventView&) { ++heardByName; }));

        Step(3);
        EXPECT_EQ(heardByName, 2u);

        ASSERT_EQ(recorder.events.size(), 2u);
        EXPECT_EQ(recorder.events[0].event, "lean"_intern);
        EXPECT_EQ(recorder.events[0].clip, "sway"_intern);
        EXPECT_EQ(recorder.events[0].layer, "upper"_intern);
        EXPECT_EQ(recorder.events[0].node, &Node("Hero"));
        EXPECT_EQ(recorder.events[1].event, "half"_intern);
        EXPECT_EQ(recorder.events[1].layer, PoolString{});

        Step(4);
        EXPECT_EQ(recorder.Count("half"_intern), 2u) << "once in each loop";
    }

    TEST_F(AnimatorComponentTest, AHandlerMayPlayAndRemove) {
        ASSERT_NO_FATAL_FAILURE(Load(kScenesXml));
        AnimatorComponent& hero = Animator("Hero");
        // Two events of one step: the second is not sent once the first took the node away
        hero._events = {MakeEvent("bend"_intern, 0.25f, "one"_intern), MakeEvent("bend"_intern, 0.25f, "two"_intern)};
        ClipEventRecorder recorder;
        recorder.then = [this](const AnimationEvents::AnimationClipEvent& e) { GetScene().GetRootNode().RemoveChild(e.node); };

        Step();
        EXPECT_EQ(recorder.events.size(), 1u);
        EXPECT_EQ(FindNodeBelow(GetScene().GetRootNode(), "Hero"), nullptr);

        AnimatorComponent& plain = Animator("Plain");
        plain._events = {MakeEvent("bend"_intern, 0.5f, "swing"_intern), MakeEvent("bend"_intern, 0.75f, "drop"_intern)};
        plain.OnPropertyWritten("events");
        recorder.then = [](const AnimationEvents::AnimationClipEvent& e) { Require(e.node->GetComponent<AnimatorComponent>().Get()).Play("sway"_intern, {.fade = 0.0f}); };

        Step(2);
        EXPECT_EQ(recorder.Count("swing"_intern), 1u);
        EXPECT_EQ(recorder.Count("drop"_intern), 0u) << "the clip was switched at the swing";
        EXPECT_EQ(Animator("Plain")._clip, "sway"_intern);

        recorder.then = [](const AnimationEvents::AnimationClipEvent& e) { e.node->RemoveComponent("AnimatorComponent"_intern); };
        ASSERT_TRUE(Animator("Plain").Play("bend"_intern, {.fade = 0.0f}));
        Step(3);
        EXPECT_EQ(recorder.Count("swing"_intern), 2u);
        EXPECT_FALSE(Node("Plain").GetComponent<AnimatorComponent>()) << "removed by its own event";
        Step();
    }

    TEST_F(AnimatorComponentTest, RootMotionMovesTheNodeThroughItsScaleAndTurnAndIsOffByDefault) {
        ASSERT_NO_FATAL_FAILURE(Load(kWalkersXml));

        Step(6);

        // 1.5 loops of 2 units, doubled by the scale, along -Z after the quarter turn
        ExpectVecNear(Require(Node("Walker").FindTransform()).GetPosition(), {0.0f, 0.0f, -6.0f}, 1e-4f);
        ExpectVecNear(Shown("Walker", "hips"_intern).translation, {});
        ExpectVecNear(Require(Node("Treadmill").FindTransform()).GetPosition(), {});
        ExpectVecNear(Shown("Treadmill", "hips"_intern).translation, {1.0f, 0.0f, 0.0f});
    }

    TEST_F(AnimatorComponentTest, LayersAndEventsAreReadFromAndWrittenToXml) {
        ASSERT_NO_FATAL_FAILURE(Load(kScenesXml));

        const IntrusivePtr<SceneNode> copy = GetScene().DuplicateNode(Node("Hero"));

        ASSERT_TRUE(copy);
        const auto animator = copy->GetComponent<AnimatorComponent>();
        ASSERT_TRUE(animator);
        ASSERT_EQ(animator->_layers.size(), 1u);
        const AnimatorLayer& layer = animator->_layers.front();
        EXPECT_EQ(layer.name, "upper"_intern);
        EXPECT_EQ(layer.clip, "sway"_intern);
        ASSERT_EQ(layer.joints.size(), 1u);
        EXPECT_EQ(layer.joints.front(), "tip"_intern);
        EXPECT_EQ(animator->_events, Animator("Hero")._events);
        ASSERT_EQ(animator->_events.size(), 2u);
        EXPECT_EQ(animator->_events.front().time, 0.5f);
    }

    TEST_F(AnimatorComponentTest, AModelThatChangesUnderItIsPlayedByTheSameFields) {
        ASSERT_NO_FATAL_FAILURE(Load(kScenesXml));
        AnimatorComponent& animator = Animator("Plain");
        ModelRendererComponent& renderer = Renderer("Plain");
        Step();

        renderer.ReloadModel();
        CoreManager::GetTime().Hold();
        _manager->UpdateAll();
        ExpectSameRotation(Shown("Plain", "tip"_intern).rotation, Sampled("Plain", "bend"_intern, "tip"_intern, 0.25f).rotation);

        renderer._model = "test_animator/walker.glb"_intern;
        renderer.OnPropertyWritten("model");
        ASSERT_TRUE(animator.Play("walk"_intern));
        Step();
        ExpectVecNear(Shown("Plain", "hips"_intern).translation, {0.5f, 0.0f, 0.0f});
    }

    TEST_F(AnimatorComponentTest, AnUnknownNameIsOneErrorAndANodeWithoutAModelRendererOneWarning) {
        ASSERT_NO_FATAL_FAILURE(Load(kScenesXml));
        AnimatorComponent& animator = Animator("Hero");
        animator._layers.front().joints.push_back("tail"_intern);
        LogRecorder log;
        Step();

        EXPECT_FALSE(animator.Play("fly"_intern));
        EXPECT_FALSE(animator.Play("fly"_intern));
        EXPECT_FALSE(animator.Play("bend"_intern, {}, "legs"_intern));
        EXPECT_EQ(animator._clip, "bend"_intern);
        animator.OnPropertyWritten("layers");
        Node("Plain").RemoveComponent("ModelRendererComponent"_intern);
        Step(2);
        LogEvent::Flush();

        EXPECT_EQ(log.Count(LogLevel::Error, {"tail"}), 1u);
        EXPECT_EQ(log.Count(LogLevel::Error, {"fly"}), 1u);
        EXPECT_EQ(log.Count(LogLevel::Error, {"legs"}), 1u);
        EXPECT_EQ(log.Count(LogLevel::Warning, {"Plain", "ModelRendererComponent"}), 1u);
    }

    TEST_F(AnimatorComponentTest, ContentChecksNameTheEventsThatNeverFire) {
        AnimatorComponent animator;
        animator._events = {MakeEvent("bend"_intern, 0.5f, {}), MakeEvent("bend"_intern, -1.0f, "early"_intern), MakeEvent("bend"_intern, 0.0f, "start"_intern)};
        const auto node = New<SceneNode>();
        ComponentProblems problems;

        animator.ReportProblems(*node, problems);

        EXPECT_EQ(problems.GetAll().size(), 2u);
    }

    TEST_F(AnimatorComponentTest, ContentChecksNameTheNumbersAndTheLayersThatCannotPlay) {
        const auto problemsOf = [](AnimatorComponent& animator) {
            const auto node = New<SceneNode>();
            ComponentProblems problems;
            animator.ReportProblems(*node, problems);
            return problems;
        };
        static constexpr auto kNamedLayer = [] {
            AnimatorLayer layer;
            layer.name = "upper"_intern;
            layer.joints = {"tip"_intern};
            return layer;
        };
        AnimatorComponent sound;
        sound._layers = {kNamedLayer()};
        EXPECT_TRUE(problemsOf(sound).GetAll().empty());

        struct Case {
            const char* what;
            const char* field;
            void (*make)(AnimatorComponent&);
        };
        const Case cases[] = {
            {"a negative speed", "speed", [](AnimatorComponent& a) { a._speed = -1.0f; }},
            {"a speed that is not a number", "speed", [](AnimatorComponent& a) { a._speed = std::nanf(""); }},
            {"a negative fade", "fade", [](AnimatorComponent& a) { a._fade = -0.1f; }},
            {"a fade that is not a number", "fade", [](AnimatorComponent& a) { a._fade = std::nanf(""); }},
            {"a layer without a name", "layers", [](AnimatorComponent& a) { a._layers.resize(1); }},
            {"two layers of a name", "layers", [](AnimatorComponent& a) { a._layers = {kNamedLayer(), kNamedLayer()}; }},
            {"a negative weight", "layers",
             [](AnimatorComponent& a) {
                 a._layers = {kNamedLayer()};
                 a._layers[0].weight = -1.0f;
             }},
            {"a weight that is not a number", "layers",
             [](AnimatorComponent& a) {
                 a._layers = {kNamedLayer()};
                 a._layers[0].weight = std::nanf("");
             }},
            {"a negative layer speed", "layers",
             [](AnimatorComponent& a) {
                 a._layers = {kNamedLayer()};
                 a._layers[0].speed = -1.0f;
             }},
            {"a joint without a name", "layers",
             [](AnimatorComponent& a) {
                 a._layers = {kNamedLayer()};
                 a._layers[0].joints.emplace_back();
             }},
        };
        for (const Case& c : cases) {
            AnimatorComponent animator;
            c.make(animator);
            const ComponentProblems problems = problemsOf(animator);
            ASSERT_EQ(problems.GetAll().size(), 1u) << c.what;
            EXPECT_EQ(problems.GetAll()[0].severity, ContentSeverity::Error) << c.what;
            EXPECT_EQ(problems.GetAll()[0].field, c.field) << c.what;
        }
    }

    TEST_F(AnimatorComponentTest, ASteadyUpdateAndFillAllocateNothing) {
        const auto renderer = New<RecordingRenderer>();
        renderer->SetGpuDevice(New<RecordingGpuDevice>());
        renderer->SetImageDecoder(&DecodePngOrJpegImage);
        CoreManager::GetRendererManager().SetRenderer(renderer);
        ASSERT_NO_FATAL_FAILURE(Load(kScenesXml));
        SceneSpatialSystem& system = *GetScene().FindSystem<SceneSpatialSystem>();
        const auto loop = [&] {
            for (int i = 0; i < 8; ++i) {
                Step();
                system.Fill(*renderer);
            }
        };
        loop();

        ExpectNoAllocations(loop);
    }

}  // namespace BECore::Tests
