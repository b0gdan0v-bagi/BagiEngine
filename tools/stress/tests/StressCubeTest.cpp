#include <BECore/Renderer/Render3D/Renderer3DConstants.h>
#include <Common/LogRecorder.h>
#include <Common/RecordingGpuDevice.h>
#include <Events/ApplicationEvents.h>
#include <Stress/StressNames.h>
#include <gtest/gtest.h>
#include <tests/StressSceneFixture.h>

namespace BECore::Stress::Tests {

    namespace {

        using BECore::Tests::RecordingGpuDevice;
        using BECore::Tests::RecordingRenderer;

        /// Notes how much the renderer had drawn when the last pass of the device began
        class OrderedGpuDevice : public RecordingGpuDevice {
        public:
            explicit OrderedGpuDevice(const RecordingRenderer& renderer) : _renderer(renderer) {}

            void BeginPass(const PassDesc& desc) override {
                drawnBeforeThePass = _renderer.calls.size();
                RecordingGpuDevice::BeginPass(desc);
            }

            size_t drawnBeforeThePass = 0;

        private:
            const RecordingRenderer& _renderer;
        };

    }  // namespace

    class StressCubeTest : public StressSceneFixture {
    protected:
        void StartCube() {
            StartGame({"--stress-scene=cube"});
            ASSERT_EQ(_manager->GetActiveScene()->GetName(), StressNames::cube);
        }

        IntrusivePtr<OrderedGpuDevice> GiveADevice() {
            IntrusivePtr<OrderedGpuDevice> device = New<OrderedGpuDevice>(*_renderer);
            _renderer->SetGpuDevice(device);
            return device;
        }

        /// The draws of a frame: the cube and the floor into the shadow map, then both into the picture
        static constexpr size_t kDrawsPerFrame = 4;
        static constexpr size_t kLitCube = 2;
        static constexpr size_t kLitFloor = 3;

        /// The model matrix of draw @p draw
        static Mat4 ModelOf(const RecordingGpuDevice& device, size_t draw) {
            return device.draws[draw].ConstantsAs<DrawConstants>(ConstantsSlot::Draw).model;
        }
    };

    TEST_F(StressCubeTest, TheShadowMapThenTheCubeAboveItsFloorAndTheTwoDDrawsFollow) {
        StartCube();
        const auto device = GiveADevice();

        Update();
        Draw();

        EXPECT_TRUE(device->errors.empty()) << device->errors.front().c_str();
        const auto passes = device->CommandsOf(BECore::Tests::GpuCommandKind::BeginPass);
        ASSERT_EQ(passes.size(), 2u);
        EXPECT_FALSE(passes[0]->pass.colorAttachment) << "the shadow map first";
        ASSERT_TRUE(passes[0]->pass.depth.has_value());
        EXPECT_TRUE(passes[1]->pass.colorAttachment);
        EXPECT_TRUE(passes[1]->pass.depth.has_value());
        EXPECT_EQ(passes[1]->pass.colorLoadOp, PassLoadOp::Load) << "the frame's colour stays";
        ASSERT_EQ(device->draws.size(), kDrawsPerFrame);
        EXPECT_EQ(ModelOf(*device, 0), ModelOf(*device, kLitCube)) << "the cube casts from where it is drawn";
        EXPECT_EQ(ModelOf(*device, 1), ModelOf(*device, kLitFloor));
        const auto& cube = device->draws[kLitCube];
        const auto& floor = device->draws[kLitFloor];
        EXPECT_EQ(cube.depthTextures[1], passes[0]->pass.depth->texture);
        EXPECT_EQ(floor.depthTextures[1], passes[0]->pass.depth->texture);
        ASSERT_NE(cube.textures[0], nullptr);
        ASSERT_NE(floor.textures[0], nullptr);
        EXPECT_GT(cube.textures[0]->GetWidth(), 1.0f) << "the checker, not the white texel of an untextured mesh";
        EXPECT_NE(floor.textures[0], cube.textures[0]);
        EXPECT_NE(floor.ConstantsAs<DrawConstants>(ConstantsSlot::Draw).tint, cube.ConstantsAs<DrawConstants>(ConstantsSlot::Draw).tint) << "a tint of its own";
        EXPECT_EQ(floor.vertexBuffer, cube.vertexBuffer) << "one mesh";
        EXPECT_EQ(device->drawnBeforeThePass, 0u);
        EXPECT_FALSE(_renderer->calls.empty()) << "the 2D nodes after the cube";
    }

    TEST_F(StressCubeTest, TheCubeTurnsWithTheGameClockAndNothingIsMadeTwice) {
        StartCube();
        const auto device = GiveADevice();
        Update();
        Draw();
        const uint32_t buffers = device->buffersCreated;
        const uint32_t textures = _renderer->texturesCreated;

        Draw();  // the same moment
        SetCount(7);
        Update();
        Draw();

        ASSERT_EQ(device->draws.size(), 3 * kDrawsPerFrame) << "one cube and one floor a frame whatever the count";
        EXPECT_EQ(ModelOf(*device, kDrawsPerFrame + kLitCube), ModelOf(*device, kLitCube));
        EXPECT_NE(ModelOf(*device, 2 * kDrawsPerFrame + kLitCube), ModelOf(*device, kLitCube));
        EXPECT_EQ(ModelOf(*device, 2 * kDrawsPerFrame + kLitFloor), ModelOf(*device, kLitFloor)) << "the floor stays";
        EXPECT_EQ(device->buffersCreated, buffers);
        EXPECT_EQ(device->pipelinesCreated, 2u) << "the shadow map's and the shadowed one";
        EXPECT_EQ(device->depthTexturesCreated, 2u) << "the screen's and the shadow map";
        EXPECT_EQ(_renderer->texturesCreated, textures);
    }

    TEST_F(StressCubeTest, ARendererThatCannotDrawThreeDIsNamedOnceAndDrawsTheRest) {
        StartCube();
        BECore::Tests::LogRecorder log;

        for (int frame = 0; frame < 3; ++frame) {
            Update();
            Draw();
        }
        LogEvent::Flush();

        EXPECT_EQ(log.Count(LogLevel::Error, {"StressCubeComponent", "the recording renderer has no GPU device set"}), 1u);
        EXPECT_FALSE(_renderer->calls.empty());
    }

    TEST_F(StressCubeTest, AnotherRendererGetsACubeOfItsOwn) {
        StartCube();
        const auto first = GiveADevice();
        Update();
        Draw();

        _renderer = New<RecordingRenderer>();
        CoreManager::GetRendererManager().SetRenderer(_renderer);
        const auto second = GiveADevice();
        Draw();

        EXPECT_EQ(first->draws.size(), kDrawsPerFrame);
        EXPECT_EQ(first->GetRefCount(), 1) << "nothing of the cube holds the old device";
        EXPECT_GT(second->buffersCreated, 0u);
        ASSERT_EQ(second->draws.size(), kDrawsPerFrame);
        EXPECT_TRUE(second->errors.empty());
    }

    TEST_F(StressCubeTest, TheCleanUpLetsGoOfTheCubeAndNothingIsDrawnAfterIt) {
        StartCube();
        const auto device = GiveADevice();
        Update();
        Draw();
        const int32_t held = device->GetRefCount();
        const uint32_t waited = _renderer->waitIdleCalls;

        ApplicationEvents::ApplicationCleanUpEvent::Emit();

        EXPECT_LT(device->GetRefCount(), held);
        EXPECT_GT(_renderer->waitIdleCalls, waited);
        Draw();
        EXPECT_EQ(device->draws.size(), kDrawsPerFrame);
    }

}  // namespace BECore::Stress::Tests
