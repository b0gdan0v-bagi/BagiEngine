#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/GuideModelExample.h>
#include <BECore/Input/UIInput.h>
#include <BECore/Logger/LogEvent.h>
#include <BECore/Model/ModelPose.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Renderer/RendererManager.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Scene/ComponentProblems.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/Spatial/ModelRendererComponent.h>
#include <BECore/Time/FrameDemand.h>
#include <BECore/Time/Time.h>
#include <Common/ContentFilesCheck.h>
#include <Common/EngineEnvironment.h>
#include <Common/LogRecorder.h>
#include <Common/Printers.h>
#include <Common/RecordingGpuDevice.h>
#include <Common/RecordingRenderer.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Common/UIInputEvents.h>
#include <CoreSDL/ImageFile.h>
#include <Generated/GuideModelExample.gen.hpp>
#include <cmath>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        using namespace GuideModelExample;

        constexpr float kQuarterSecond = 0.25f;  // a quarter of the walk, and the longest frame of the clock
        constexpr float kSameRotation = 1e-5f;
        constexpr Vec2 kOutput{1280.0f, 720.0f};
        constexpr Vec2 kOnTheFigure{kOutput.x * 0.5f, kOutput.y * 0.5f};  // the camera of the example looks at its hips
        constexpr Vec2 kBesideTheFigure{kOutput.x * 0.1f, kOutput.y * 0.5f};

        /// Absolute: `__FILE__` is relative to the build folder with a ccache `base_dir`, and the engine's `FileSystem` refuses a relative path with `..`
        Path EngineRoot() {
            return AbsoluteNormalPath(Path(__FILE__).Parent().Parent().Parent());
        }

        Path ExampleConfig() {
            return EngineRoot() / "docs" / "guide" / "examples" / "model" / "config";
        }

        bool IsSameRotation(const Quat& a, const Quat& b) {
            return std::abs(Dot(a, b)) > 1.0f - kSameRotation;
        }

    }  // namespace

    /// The example scene over the figure the page has the reader copy, as a content layer of its own; nothing is written into the repository
    class GuideModelExampleTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            _dir = TestTempDirectory("guide_model");
            MakeEmptyDirectory(_dir);
            MakeDirectory(_dir / "models");
            const Vector<uint8_t> figure = ReadFileBytes(EngineRoot() / "tools" / "stress" / "assets" / "models" / "crowd_figure.glb");
            WriteFile(_dir / "models" / "figure.glb", StringView(reinterpret_cast<const char*>(figure.data()), figure.size()));
            _assetLayers = CoreManager::GetFileSystem().GetMountLayers(MountPoints::assets);
            ASSERT_TRUE(CoreManager::GetFileSystem().Mount(MountPoints::assets, _dir));
            CoreManager::GetResourceManager().ClearCache();

            const auto renderer = New<RecordingRenderer>();
            renderer->width = kOutput.x;
            renderer->height = kOutput.y;
            renderer->SetGpuDevice(New<RecordingGpuDevice>());
            renderer->SetImageDecoder(&DecodePngOrJpegImage);
            CoreManager::GetRendererManager().SetRenderer(renderer);
        }

        void TearDown() override {
            EngineEnvironment::UseSceneManager({});
            _manager.Reset();
            CoreManager::GetRendererManager().SetRenderer({});
            CoreManager::GetResourceManager().ClearCache();
            CoreManager::GetTime().Reset();
            CoreManager::GetFrameDemand().Reset();
            FileSystem& files = CoreManager::GetFileSystem();
            files.Unmount(MountPoints::assets);
            for (const Path& layer : _assetLayers) {
                files.Mount(MountPoints::assets, layer);
            }
            RemoveDirectory(_dir);
        }

        /// Loads the example's scene and draws it once, as a pointer target and the pick need. Use through ASSERT_NO_FATAL_FAILURE
        void Load() {
            XmlDeserializer deserializer;
            ASSERT_TRUE(deserializer.LoadFromString(ReadFile(ExampleConfig() / "SceneConfig.xml")));
            _manager = New<SceneManager>();
            _manager->Deserialize(deserializer);
            ASSERT_FALSE(deserializer.HasErrors());
            _manager->Initialize();
            EngineEnvironment::UseSceneManager(_manager);
            _manager->DrawAll();
        }

        void Step(int frames = 1) {
            for (int i = 0; i < frames; ++i) {
                CoreManager::GetTime().Advance(kQuarterSecond);
                _manager->UpdateAll();
            }
        }

        static void Click(const Vec2& at) {
            CoreManager::GetUIInput().DispatchMouseButtonDown(Button(at.x, at.y, true));
            CoreManager::GetUIInput().DispatchMouseButtonUp(Button(at.x, at.y, false));
        }

        SceneNode& Figure() const {
            return Require(FindNodeBelow(Require(_manager->GetSceneByName("DemoScene"_intern)).GetRootNode(), "Figure"));
        }

        AnimatorComponent& Animator() const {
            return Require(Figure().GetComponent<AnimatorComponent>().Get());
        }

        IntrusivePtr<GuideFigureComponent> AddGuideComponent() const {
            auto component = New<GuideFigureComponent>();
            Figure().AddComponent(component);
            return component;
        }

        Path _dir;
        Vector<Path> _assetLayers;
        IntrusivePtr<SceneManager> _manager;
    };

    TEST_F(GuideModelExampleTest, TheExampleLoadsAndPlaysWithNothingToReport) {
        ExpectContentFilesAtCurrentVersion(ExampleConfig());
        const LogRecorder log;

        ASSERT_NO_FATAL_FAILURE(Load());
        Step(4);
        _manager->DrawAll();
        LogEvent::Flush();

        // An unknown clip, joint or model is a logged error
        EXPECT_EQ(log.Count(LogLevel::Warning, {}), 0u);
        EXPECT_EQ(log.Count(LogLevel::Error, {}), 0u);
        const ModelRendererComponent& renderer = Require(Figure().GetComponent<ModelRendererComponent>().Get());
        ASSERT_TRUE(renderer.GetModel());
        EXPECT_TRUE(renderer.GetModel()->GetData().warnings.empty());
        for (const auto& component : Figure().GetComponents()) {
            ComponentProblems problems;
            component->ReportProblems(Figure(), problems);
            EXPECT_TRUE(problems.GetAll().empty());
        }
    }

    TEST_F(GuideModelExampleTest, EachFootOfTheWalkSendsAStep) {
        ASSERT_NO_FATAL_FAILURE(Load());
        const auto component = AddGuideComponent();

        Step(3);
        EXPECT_EQ(component->GetSteps(), 2u);

        Step(4);
        EXPECT_EQ(component->GetSteps(), 4u) << "two in every second of the walk";
    }

    TEST_F(GuideModelExampleTest, TheWaveTakesTheRightArmAndTheRestGoesOnWalking) {
        ASSERT_NO_FATAL_FAILURE(Load());

        Step();

        const ModelRendererComponent& renderer = Require(Figure().GetComponent<ModelRendererComponent>().Get());
        const ModelData& model = renderer.GetModel()->GetData();
        const auto isShownAs = [&](PoolString joint, PoolString clip) {
            const uint32_t node = Require(FindNode(model, joint));
            const ModelTransform sampled = SampleNode(model, model.clips[Require(FindClip(model, clip))], node, kQuarterSecond);
            return IsSameRotation(renderer.GetPose().locals[node].rotation, sampled.rotation);
        };
        EXPECT_TRUE(isShownAs("upperarm.R"_intern, "wave"_intern));
        EXPECT_FALSE(isShownAs("upperarm.R"_intern, "walk"_intern));
        EXPECT_TRUE(isShownAs("upperarm.L"_intern, "walk"_intern));
        EXPECT_TRUE(isShownAs("thigh.L"_intern, "walk"_intern));
        EXPECT_TRUE(isShownAs("shin.R"_intern, "walk"_intern));
    }

    TEST_F(GuideModelExampleTest, APressOnTheFigureStopsItAndTheNextSendsItWalking) {
        ASSERT_NO_FATAL_FAILURE(Load());
        const auto component = AddGuideComponent();
        Step();

        Click(kBesideTheFigure);
        EXPECT_EQ(Animator()._clip, GuideFigureNames::walk);

        Click(kOnTheFigure);
        EXPECT_EQ(Animator()._clip, GuideFigureNames::idle);
        const uint32_t stepsAtTheStop = component->GetSteps();
        Step(4);
        EXPECT_EQ(component->GetSteps(), stepsAtTheStop);

        Click(kOnTheFigure);
        EXPECT_EQ(Animator()._clip, GuideFigureNames::walk);
        Step(3);
        EXPECT_GT(component->GetSteps(), stepsAtTheStop);
    }

}  // namespace BECore::Tests
