#include <BECore/File/Path.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/GuideSkeletonExample.h>
#include <BECore/Input/UIInput.h>
#include <BECore/Logger/LogEvent.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Renderer/RendererManager.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Resource/TextureLibrary.h>
#include <BECore/Scene/ComponentProblems.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Time/FrameDemand.h>
#include <BECore/Time/Time.h>
#include <Common/ContentFilesCheck.h>
#include <Common/EngineEnvironment.h>
#include <Common/EvictProbe.h>
#include <Common/LogRecorder.h>
#include <Common/Printers.h>
#include <Common/RecordingRenderer.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Common/TestFiles.h>
#include <Common/UIInputEvents.h>
#include <Generated/GuideSkeletonExample.gen.hpp>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        using namespace GuideSkeletonExample;

        constexpr float kQuarterSecond = 0.25f;       // a quarter of the walk, and the longest frame of the clock
        constexpr Vec2 kOutput{640.0f, 360.0f};       // the view of the example, so a point of the scene is a point of the output
        constexpr Vec2 kOnTheKnight{470.0f, 210.0f};  // the middle of its box
        constexpr Vec2 kBetweenThem{320.0f, 210.0f};

        /// Absolute: `__FILE__` is relative to the build folder with a ccache `base_dir`, and the engine's `FileSystem` refuses a relative path with `..`
        Path ExampleConfig() {
            return AbsoluteNormalPath(Path(__FILE__).Parent().Parent().Parent()) / "docs" / "guide" / "examples" / "skeleton" / "config";
        }

    }  // namespace

    /// The example scene over the engine's sample skeleton, with the sprite entries of the example's own library
    class GuideSkeletonExampleTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            CoreManager::GetResourceManager().ClearCache();
            _renderer = New<RecordingRenderer>();
            _renderer->width = kOutput.x;
            _renderer->height = kOutput.y;
            CoreManager::GetRendererManager().SetRenderer(_renderer);

            // No loader of the test executable reads a PNG, so the example's sprites are cut from a probe texture; `SkeletonSampleTest` holds their
            // rectangles to the true atlas. The library is shared by the process, so what is added here is taken out again
            _atlas = MakeUnique<EvictProbeSprite>("GuidePuppetAtlas");
            const PoolString probePath = Require(CoreManager::GetTextureLibrary().GetSprite(_atlas->Name())).texturePath;
            XmlDeserializer deserializer;
            ASSERT_TRUE(deserializer.LoadFromString(ReadFile(ExampleConfig() / "TextureLibrary.xml")));
            _library.Load(deserializer);
            for (SpriteEntry entry : _library.GetAll()) {
                entry.texturePath = probePath;
                CoreManager::GetTextureLibrary().AddOrUpdate(entry);
            }
        }

        void TearDown() override {
            EngineEnvironment::UseSceneManager({});
            _manager.Reset();
            for (const SpriteEntry& entry : _library.GetAll()) {
                CoreManager::GetTextureLibrary().Remove(entry.name);
            }
            _atlas.reset();
            CoreManager::GetRendererManager().SetRenderer({});
            CoreManager::GetResourceManager().ClearCache();
            CoreManager::GetTime().Reset();
            CoreManager::GetFrameDemand().Reset();
        }

        /// Loads the example's scene and draws it once, as a pointer target needs. Use through ASSERT_NO_FATAL_FAILURE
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

        SceneNode& Node(StringView name) const {
            return Require(FindNodeBelow(Require(_manager->GetSceneByName("DemoScene"_intern)).GetRootNode(), name));
        }

        SkeletonComponent& Skeleton(StringView name) const {
            return Require(Node(name).GetComponent<SkeletonComponent>().Get());
        }

        IntrusivePtr<GuidePuppetComponent> AddGuideComponent(StringView name) const {
            auto component = New<GuidePuppetComponent>();
            Node(name).AddComponent(component);
            return component;
        }

        /// One list of vertices per draw of the puppet's atlas, in draw order: the walker first
        Vector<Vector<GeometryVertex>> DrawPuppets() {
            const IntrusivePtr<IResource> atlas = _atlas->Cached();
            _renderer->ClearCalls();
            _manager->DrawAll();
            Vector<Vector<GeometryVertex>> puppets;
            for (const DrawCall& call : _renderer->calls) {
                if (call.texture == atlas.Get()) {
                    puppets.push_back(call.vertices);
                }
            }
            return puppets;
        }

        TextureLibrary _library;  // the example's, as written
        UniquePtr<EvictProbeSprite> _atlas;
        IntrusivePtr<RecordingRenderer> _renderer;
        IntrusivePtr<SceneManager> _manager;
    };

    TEST_F(GuideSkeletonExampleTest, TheExampleLoadsAndPlaysWithNothingToReport) {
        ExpectContentFilesAtCurrentVersion(ExampleConfig());
        const LogRecorder log;

        ASSERT_NO_FATAL_FAILURE(Load());
        Step(4);
        _manager->DrawAll();
        LogEvent::Flush();

        // A skeleton, clip, skin or bone that is not there is a logged error, a sprite that does not resolve a warning
        EXPECT_EQ(log.Count(LogLevel::Warning, {}), 0u);
        EXPECT_EQ(log.Count(LogLevel::Error, {}), 0u);
        for (const StringView name : {"Walker", "Knight"}) {
            for (const auto& component : Node(name).GetComponents()) {
                ComponentProblems problems;
                component->ReportProblems(Node(name), problems);
                EXPECT_TRUE(problems.GetAll().empty());
            }
        }
    }

    TEST_F(GuideSkeletonExampleTest, BothPuppetsAreDrawnAndTheWalkingOneMoves) {
        ASSERT_NO_FATAL_FAILURE(Load());
        Step();
        const Vector<Vector<GeometryVertex>> first = DrawPuppets();

        Step();
        const Vector<Vector<GeometryVertex>> second = DrawPuppets();

        ASSERT_EQ(first.size(), 2u);
        ASSERT_EQ(second.size(), 2u);
        ASSERT_EQ(first[0].size(), second[0].size());
        bool hasMoved = false;
        for (size_t i = 0; i < first[0].size(); ++i) {
            hasMoved |= first[0][i].x != second[0][i].x || first[0][i].y != second[0][i].y;
        }
        EXPECT_TRUE(hasMoved);
    }

    TEST_F(GuideSkeletonExampleTest, EachStepOfTheWalkReachesTheListenerOfItsOwnPuppetOnly) {
        ASSERT_NO_FATAL_FAILURE(Load());
        const auto walker = AddGuideComponent("Walker");
        const auto knight = AddGuideComponent("Knight");

        Step(3);
        EXPECT_EQ(walker->GetSteps(), 2u);

        Step(4);
        EXPECT_EQ(walker->GetSteps(), 4u) << "two in every loop of the walk";
        EXPECT_EQ(knight->GetSteps(), 0u);
    }

    TEST_F(GuideSkeletonExampleTest, APressOnTheKnightSendsItWalkingAndTheNextStopsIt) {
        ASSERT_NO_FATAL_FAILURE(Load());
        const auto component = AddGuideComponent("Knight");
        Step();

        Click(kBetweenThem);
        EXPECT_EQ(Skeleton("Knight")._clip, GuidePuppetNames::idle);

        Click(kOnTheKnight);
        EXPECT_EQ(Skeleton("Knight")._clip, GuidePuppetNames::walk);
        Step(3);
        const uint32_t stepsOfTheWalk = component->GetSteps();
        EXPECT_GT(stepsOfTheWalk, 0u);

        Click(kOnTheKnight);
        EXPECT_EQ(Skeleton("Knight")._clip, GuidePuppetNames::idle);
        Step(4);
        EXPECT_EQ(component->GetSteps(), stepsOfTheWalk);
    }

}  // namespace BECore::Tests
