// What a post step and a UI transition make while they run is gone when they stop.

#include <BECore/Renderer/Render3D/Mesh.h>
#include <BECore/Renderer/Render3D/MeshData.h>
#include <BECore/Renderer/Render3D/Renderer3D.h>
#include <BECore/Renderer/Render3D/Scene3D.h>
#include <BECore/Time/Time.h>
#include <Common/RecordingGpuDevice.h>
#include <Common/RecordingRenderer.h>
#include <Common/ReturnsToBaseline.h>
#include <Common/UITestSupport.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr uint32_t kOutputWidth = 320;
        constexpr uint32_t kOutputHeight = 200;

        /// A scene of one lit cube; each case switches one step of the post chain
        class ReturnsToBaselinePostTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                _renderer.width = static_cast<float>(kOutputWidth);
                _renderer.height = static_cast<float>(kOutputHeight);
                _renderer.SetGpuDevice(_device);
                _cube = Mesh::Create(*_device, MakeUnitCube(), "cube"_intern);
                _scene.instances.push_back(MeshInstance{_cube.Get(), Material{}, Mat4::Identity()});
            }

            /// Draws the next moment and lets go of the recording
            void RenderMoment() {
                _scene.temporal.frame = ++_moment;
                const std::expected<void, String> drawn = _renderer3D.Render(_renderer, _scene, PassDesc{});
                EXPECT_TRUE(drawn.has_value()) << (drawn ? "" : drawn.error().c_str());
                EXPECT_TRUE(_device->errors.empty()) << _device->errors.front().c_str();
                _device->commands.clear();
                _device->draws.clear();
            }

            /// @p off and @p on change the post settings; the steps that follow the history need two moments to run
            template <typename TOff, typename TOn>
            ::testing::AssertionResult Returns(TOff off, TOn on) {
                off(_scene.post);
                return ReturnsToBaseline(
                    {_renderer, _device.Get(), [this] { RenderMoment(); }}, [this] { RenderMoment(); },
                    [this, on] {
                        on(_scene.post);
                        RenderMoment();
                    },
                    [this, off] { off(_scene.post); });
            }

            /// A step beside the tonemapping: the chain stays, the step alone comes and goes
            template <typename TEnable>
            ::testing::AssertionResult StepReturns(TEnable enable) {
                const auto plain = [](PostSettings& post) {
                    post = {};
                    post.tonemap = Tonemap::Aces;
                };
                return Returns(plain, [plain, enable](PostSettings& post) {
                    plain(post);
                    enable(post);
                });
            }

            RecordingRenderer _renderer;
            IntrusivePtr<RecordingGpuDevice> _device = New<RecordingGpuDevice>();
            IntrusivePtr<Mesh> _cube;
            Scene3D _scene;
            Renderer3D _renderer3D;
            uint64_t _moment = 0;
        };

        constexpr const char* kScaledTextXml = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Main"><nodes>
    <node name="Hud"><components>
      <component type="UICanvasComponent" space="Screen" scaleMode="ConstantPixelSize"><elements>
        <element type="UIElement" name="Banner" x="10" y="10" width="200" height="60" fontSize="24" color="100,110,120,255" visible="false">
          <components>
            <component type="UITextComponent" text="Victory"/>
            <component type="UITransitionComponent" duration="1" ease="Linear" scaleFrom="0.25"/>
          </components>
        </element>
      </elements></component>
    </components></node>
  </nodes></scene>
</scenes></SceneManager>)";

        constexpr double kStep = 0.125;
        constexpr int kStepsPastTheTransition = 10;

        class ReturnsToBaselineUITransitionTest : public UISceneFixture {
        protected:
            void SetUp() override {
                UISceneFixture::SetUp();
                CoreManager::GetTime().Reset();
                ASSERT_NO_FATAL_FAILURE(LoadScene(kScaledTextXml));
            }

            void TearDown() override {
                UISceneFixture::TearDown();
                CoreManager::GetTime().Reset();
            }

            void Wait(int steps) {
                for (int i = 0; i < steps; ++i) {
                    CoreManager::GetTime().Advance(kStep);
                    Draw();
                }
            }

            void SetShown(bool shown) {
                ASSERT_TRUE(_canvas->SetElementVisible("Banner"_intern, shown));
            }
        };

    }  // namespace

    TEST_F(ReturnsToBaselinePostTest, Tonemapping) {
        EXPECT_TRUE(Returns([](PostSettings& post) { post.tonemap = Tonemap::None; }, [](PostSettings& post) { post.tonemap = Tonemap::Aces; }));
    }

    TEST_F(ReturnsToBaselinePostTest, Bloom) {
        EXPECT_TRUE(StepReturns([](PostSettings& post) { post.bloom.strength = 1.0f; }));
    }

    TEST_F(ReturnsToBaselinePostTest, Fxaa) {
        EXPECT_TRUE(StepReturns([](PostSettings& post) { post.ldr.fxaa = true; }));
    }

    TEST_F(ReturnsToBaselinePostTest, Vignette) {
        EXPECT_TRUE(StepReturns([](PostSettings& post) { post.ldr.vignette.strength = 0.5f; }));
    }

    TEST_F(ReturnsToBaselinePostTest, DepthOfField) {
        EXPECT_TRUE(StepReturns([](PostSettings& post) { post.depthOfField.aperture = 1.0f; }));
    }

    TEST_F(ReturnsToBaselinePostTest, MotionBlur) {
        EXPECT_TRUE(StepReturns([](PostSettings& post) { post.motionBlur.strength = 1.0f; }));
    }

    TEST_F(ReturnsToBaselinePostTest, TemporalAntiAliasing) {
        EXPECT_TRUE(StepReturns([](PostSettings& post) { post.taa.enabled = true; }));
    }

    // A transition stretches the quads of a text: it makes no atlas for the sizes it passes through
    TEST_F(ReturnsToBaselineUITransitionTest, AScalingTextMakesNoAtlasAndStopsAskingForFrames) {
        size_t atlases = 0;
        EXPECT_TRUE(ReturnsToBaseline(
            {*_renderer, nullptr, [this] { Draw(); }},
            [this, &atlases] {
                // The atlas of the resting size is kept for good
                SetShown(true);
                Wait(kStepsPastTheTransition);
                atlases = CoreManager::GetFontAtlasLibrary().GetAtlasCount();
                SetShown(false);
                Wait(kStepsPastTheTransition);
            },
            [this, &atlases] {
                SetShown(true);
                for (int i = 0; i < kStepsPastTheTransition / 2; ++i) {
                    Wait(1);
                    EXPECT_EQ(CoreManager::GetFontAtlasLibrary().GetAtlasCount(), atlases);
                }
            },
            [this] {
                SetShown(false);
                Wait(kStepsPastTheTransition);
            }));
        EXPECT_GT(atlases, 0u);
    }

}  // namespace BECore::Tests
