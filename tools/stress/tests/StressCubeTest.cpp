#include <BECore/Renderer/Render3D/Renderer3DConstants.h>
#include <Common/LogRecorder.h>
#include <Common/RecordingGpuDevice.h>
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

        /// The parts of a frame, in the order they are drawn into the shadow map and again into the picture
        static constexpr size_t kParts = 3;
        static constexpr size_t kBody = 0;
        static constexpr size_t kFace = 1;
        static constexpr size_t kFloor = 2;
        static constexpr size_t kDrawsPerFrame = 2 * kParts;

        /// The draw of @p part into the picture in the frame @p frame
        static const BECore::Tests::RecordedDraw& Lit(const RecordingGpuDevice& device, size_t part, size_t frame = 0) {
            return device.draws[frame * kDrawsPerFrame + kParts + part];
        }

        static InstanceData InstanceOf(const BECore::Tests::RecordedDraw& draw) {
            return draw.InstanceAs<InstanceData>(0);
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
        ASSERT_EQ(device->draws.size(), kDrawsPerFrame);
        for (size_t part = 0; part < kParts; ++part) {
            EXPECT_EQ(Lit(*device, part).depthTextures[1], passes[0]->pass.depth->texture) << part;
        }
        const InstanceData body = InstanceOf(Lit(*device, kBody));
        const InstanceData face = InstanceOf(Lit(*device, kFace));
        const InstanceData floor = InstanceOf(Lit(*device, kFloor));
        EXPECT_EQ(body.model, face.model) << "one node";
        EXPECT_NE(body.tint, face.tint) << "a material of its own";
        EXPECT_NE(floor.tint, body.tint);
        EXPECT_LT(floor.model.TransformPoint({}).y, body.model.TransformPoint({}).y);
        EXPECT_EQ(device->drawnBeforeThePass, 0u);
        EXPECT_FALSE(_renderer->calls.empty()) << "the 2D nodes of the scene";
    }

    TEST_F(StressCubeTest, BothLampsReachTheCubeAndTheFloor) {
        StartCube();
        const auto device = GiveADevice();

        Update();
        Draw();

        ASSERT_EQ(device->draws.size(), kDrawsPerFrame);
        EXPECT_EQ(_renderer->TakeRenderCounters().localLights, 2u);
        for (size_t part = 0; part < kParts; ++part) {
            EXPECT_EQ(InstanceOf(Lit(*device, part)).params.w, 2.0f) << part;
        }
    }

    TEST_F(StressCubeTest, TheCubeTurnsWithTheGameClockAndNothingIsMadeTwice) {
        StartCube();
        const auto device = GiveADevice();
        Update();
        Draw();
        const uint32_t buffers = device->buffersCreated;

        Draw();  // the same moment
        SetCount(7);
        Update();
        Draw();

        ASSERT_EQ(device->draws.size(), 3 * kDrawsPerFrame) << "one cube and one floor a frame whatever the count";
        EXPECT_EQ(InstanceOf(Lit(*device, kBody, 1)).model, InstanceOf(Lit(*device, kBody)).model);
        EXPECT_NE(InstanceOf(Lit(*device, kBody, 2)).model, InstanceOf(Lit(*device, kBody)).model);
        EXPECT_EQ(InstanceOf(Lit(*device, kFloor, 2)).model, InstanceOf(Lit(*device, kFloor)).model) << "the floor stays";
        EXPECT_EQ(device->buffersCreated, buffers);
    }

    TEST_F(StressCubeTest, ARendererThatCannotDrawThreeDIsNamedOnceAndDrawsTheRest) {
        StartCube();
        BECore::Tests::LogRecorder log;

        for (int frame = 0; frame < 3; ++frame) {
            Update();
            Draw();
        }
        LogEvent::Flush();

        EXPECT_EQ(log.Count(LogLevel::Error, {"Scene 'StressCube': cannot draw in 3D", "the recording renderer has no GPU device set"}), 1u);
        EXPECT_FALSE(_renderer->calls.empty());
    }

}  // namespace BECore::Stress::Tests
