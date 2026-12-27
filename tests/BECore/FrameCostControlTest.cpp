#include <BECore/Control/ControlService.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Profiler/Alloc/AllocTracker.h>
#include <BECore/Profiler/FrameStats/FrameStatsCollector.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Renderer/Render3D/RenderQuality.h>
#include <BECore/Renderer/RendererManager.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/Spatial/FrameCostControl.h>
#include <BECore/Scene/Spatial/SceneSpatialSystem.h>
#include <Common/ControlTestSupport.h>
#include <Common/EngineEnvironment.h>
#include <Common/RecordingGpuDevice.h>
#include <Common/RecordingRenderer.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        // A box with a face of its own is two draws of few triangles, a sphere one draw of many
        constexpr const char* kSceneXml = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Space"><nodes>
    <node name="Eye"><components>
      <component type="TransformComponent" z="8"/>{}
    </components></node>
    <node name="Crate"><components>
      <component type="TransformComponent" x="-2"/><component type="MeshRendererComponent"><faceMaterial><tint r="255" g="0" b="0" a="255"/></faceMaterial></component>
    </components></node>
    <node name="Ball"><components>
      <component type="TransformComponent" x="2"/><component type="MeshRendererComponent" shape="Sphere"/>
    </components></node>
  </nodes></scene>
</scenes></SceneManager>)";

        constexpr const char* kCamera = R"(<component type="Camera3DComponent"/>)";

        /// What the frame statistics count for every frame here: the recording device counts nothing into its renderer
        constexpr uint64_t kFrameTriangles = 5000;
        constexpr uint32_t kFrameDrawCalls = 40;

    }  // namespace

    class FrameCostControlTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            _renderer = New<RecordingRenderer>();
            _renderer->SetGpuDevice(New<RecordingGpuDevice>());
            CoreManager::GetRendererManager().SetRenderer(_renderer);
            _quality.Initialize(RenderQualitySettings{});
            RegisterFrameCostControl(_service, [this] { return _manager ? _manager->GetActiveScene() : nullptr; }, _quality, _frames);
        }

        void TearDown() override {
            _manager.Reset();
            CoreManager::GetRendererManager().SetRenderer({});
        }

        void Load(StringView camera = kCamera) {
            XmlDeserializer deserializer;
            const String xml = Format(kSceneXml, camera);
            ASSERT_TRUE(deserializer.LoadFromString(xml.c_str()));
            _manager = New<SceneManager>();
            _manager->Deserialize(deserializer);
            ASSERT_FALSE(deserializer.HasErrors());
            _manager->Initialize();
        }

        SceneSpatialSystem& System() const {
            return *_manager->GetActiveScene()->FindSystem<SceneSpatialSystem>();
        }

        /// The answer to `frame_costs`, with the frame it waits for drawn when @p draws
        ControlReply Ask(StringView params = "{}", bool draws = true) {
            ControlReply reply;
            _service.Post(MakeRequestText(1, "frame_costs", params), [&reply](const String& text) { reply = ControlReply(text); });
            _service.Drain();
            _frames.BeginFrame();
            if (draws && _manager) {
                System().Draw();
            }
            RenderCounters counters;
            counters.triangles = kFrameTriangles;
            counters.drawCalls = kFrameDrawCalls;
            _frames.EndFrame(counters, AllocTracker::GetTotals());
            _service.EndFrame();
            return reply;
        }

        /// The `result` of an answer that succeeded
        static JsonView ResultOf(const ControlReply& reply) {
            EXPECT_TRUE(reply.IsOk()) << String(reply.Text()).c_str();
            return MemberOf(reply.View(), "result");
        }

        static Vector<String> NamesOf(JsonView result) {
            Vector<String> names;
            for (const JsonView source : MemberOf(result, "sources").Items()) {
                names.push_back(StringOf(source, "name"));
            }
            return names;
        }

        ControlService _service;
        RenderQuality _quality;
        FrameStatsCollector _frames;
        IntrusivePtr<RecordingRenderer> _renderer;
        IntrusivePtr<SceneManager> _manager;
    };

    TEST_F(FrameCostControlTest, TheSourcesComeHeaviestFirstByWhatIsAskedAndCutToTheLimit) {
        ASSERT_NO_FATAL_FAILURE(Load());

        const ControlReply byTriangles = Ask();
        const JsonView result = ResultOf(byTriangles);
        EXPECT_EQ(BoolOf(result, "drawn"), true);
        EXPECT_EQ(StringOf(result, "scene"), "Space");
        EXPECT_EQ(StringOf(result, "quality"), "high");
        EXPECT_EQ(NamesOf(result), (Vector<String>{"Ball", "Crate"}));
        EXPECT_EQ(IntOf(result, "total"), 2);
        EXPECT_FALSE(BoolOf(result, "truncated").has_value());
        const JsonView main = MemberOf(MemberOf(result, "passes"), "main");
        EXPECT_EQ(IntOf(main, "drawCalls"), 3);
        // The whole frame is what the statistics counted, not the sum of the passes
        EXPECT_EQ(IntOf(MemberOf(result, "frame"), "triangles"), static_cast<int64_t>(kFrameTriangles));
        EXPECT_EQ(IntOf(MemberOf(result, "frame"), "drawCalls"), static_cast<int64_t>(kFrameDrawCalls));

        const ControlReply byDrawCalls = Ask(R"({"sort":"drawCalls","limit":1})");
        const JsonView cut = ResultOf(byDrawCalls);
        EXPECT_EQ(NamesOf(cut), Vector<String>{"Crate"});
        EXPECT_EQ(IntOf(cut, "total"), 2);
        EXPECT_EQ(BoolOf(cut, "truncated"), true);
    }

    TEST_F(FrameCostControlTest, ALimitOrASortOutOfRangeIsInvalidParams) {
        ASSERT_NO_FATAL_FAILURE(Load());

        for (const StringView params : {R"({"limit":0})", R"({"limit":101})", R"({"limit":"5"})", R"({"sort":"instances"})", R"({"sort":1})"}) {
            SCOPED_TRACE(String(params).c_str());
            EXPECT_EQ(Ask(params).ErrorCode(), "invalid_params");
        }
    }

    TEST_F(FrameCostControlTest, AFrameThatDrewNo3DIsAnAnswerThatSaysWhy) {
        const auto noteOf = [this](bool draws) {
            const ControlReply reply = Ask("{}", draws);
            const JsonView result = ResultOf(reply);
            EXPECT_EQ(BoolOf(result, "drawn"), false);
            EXPECT_TRUE(NamesOf(result).empty());
            return StringOf(result, "note");
        };
        const auto says = [](const String& note, const char* words) { EXPECT_NE(note.find(words), String::npos) << note.c_str(); };

        ASSERT_NO_FATAL_FAILURE(Load());
        says(noteOf(false), "was not drawn");

        _renderer->SetGpuDevice({});
        says(noteOf(true), "draws no 3D");

        _renderer->SetGpuDevice(New<RecordingGpuDevice>());
        ASSERT_NO_FATAL_FAILURE(Load(""));
        says(noteOf(true), "Camera3DComponent");
    }

    TEST_F(FrameCostControlTest, WithoutAnActiveSceneThereIsNoScene) {
        EXPECT_EQ(Ask().ErrorCode(), "no_scene");
    }

}  // namespace BECore::Tests
