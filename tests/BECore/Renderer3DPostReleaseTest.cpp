#include <BECore/Renderer/IRenderTarget.h>
#include <BECore/Renderer/Render3D/Mesh.h>
#include <BECore/Renderer/Render3D/MeshData.h>
#include <BECore/Renderer/Render3D/Renderer3D.h>
#include <BECore/Renderer/Render3D/Scene3D.h>
#include <Common/RecordingGpuDevice.h>
#include <Common/RecordingRenderer.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr uint32_t kOutputWidth = 320;
        constexpr uint32_t kOutputHeight = 200;

        /// A scene of one lit cube drawn with every step of the post chain on
        struct ReleaseFixture {
            ReleaseFixture() : device(New<RecordingGpuDevice>()) {
                renderer.width = static_cast<float>(kOutputWidth);
                renderer.height = static_cast<float>(kOutputHeight);
                renderer.SetGpuDevice(device);
                cube = Mesh::Create(*device, MakeUnitCube(), "cube"_intern);
                scene.instances.push_back(MeshInstance{cube.Get(), Material{}, Mat4::Identity()});
                scene.post.tonemap = Tonemap::Aces;
                scene.post.bloom.strength = 1.0f;
                scene.post.ldr.fxaa = true;
                scene.post.ldr.vignette.strength = 0.5f;
                scene.post.depthOfField.aperture = 1.0f;
                scene.post.motionBlur.strength = 1.0f;
                scene.post.taa.enabled = true;
            }

            /// Records the picture of the next moment alone
            void RenderMoment() {
                device->commands.clear();
                device->draws.clear();
                scene.temporal.frame = ++moment;
                const std::expected<void, String> drawn = renderer3D.Render(renderer, scene, PassDesc{});
                EXPECT_TRUE(drawn.has_value()) << (drawn ? "" : drawn.error().c_str());
                EXPECT_TRUE(device->errors.empty()) << device->errors.front().c_str();
            }

            /// Draws two moments with the whole chain and returns every target they drew into, the recording let go of
            Vector<IntrusivePtr<IRenderTarget>> DrawWholeChain() {
                RenderMoment();
                Vector<IntrusivePtr<IRenderTarget>> targets;
                Collect(targets);
                RenderMoment();
                Collect(targets);
                device->commands.clear();
                device->draws.clear();
                return targets;
            }

            void Collect(Vector<IntrusivePtr<IRenderTarget>>& targets) const {
                for (const GpuCommand* command : device->CommandsOf(GpuCommandKind::BeginPass)) {
                    IRenderTarget* const target = command->pass.target;
                    if (target != nullptr && eastl::find(targets.begin(), targets.end(), target) == targets.end()) {
                        targets.push_back(IntrusivePtr<IRenderTarget>(target));
                    }
                }
            }

            RecordingRenderer renderer;
            IntrusivePtr<RecordingGpuDevice> device;
            IntrusivePtr<Mesh> cube;
            Scene3D scene;
            Renderer3D renderer3D;
            uint64_t moment = 0;
        };

        /// Draws the whole chain, applies @p leave, draws without the chain and expects every target of it to be gone, then draws it again
        template <typename TLeave, typename TReturn>
        void ExpectTargetsToBeGivenBack(ReleaseFixture& f, TLeave leave, TReturn comeBack) {
            const Vector<IntrusivePtr<IRenderTarget>> targets = f.DrawWholeChain();
            // The float target, the bloom's levels, the two of the LDR steps and those of the depth of field, the motion blur and the anti-aliasing
            ASSERT_GT(targets.size(), 10u);

            leave(f);
            f.RenderMoment();
            f.device->commands.clear();
            f.device->draws.clear();
            for (const IntrusivePtr<IRenderTarget>& target : targets) {
                EXPECT_EQ(target->GetRefCount(), 1) << target->GetWidth() << " x " << target->GetHeight();
            }

            comeBack(f);
            const uint32_t pipelines = f.device->pipelinesCreated;
            const uint32_t made = f.renderer.colorTargetsMade;
            f.RenderMoment();
            EXPECT_EQ(f.device->pipelinesCreated, pipelines);
            EXPECT_GT(f.renderer.colorTargetsMade, made);
            EXPECT_FALSE(f.device->draws.empty());
        }

    }  // namespace

    TEST(Renderer3DPostReleaseTest, APictureWithoutATonemapKeepsNoTargetOfTheChain) {
        ReleaseFixture f;
        ExpectTargetsToBeGivenBack(f, [](ReleaseFixture& fixture) { fixture.scene.post.tonemap = Tonemap::None; }, [](ReleaseFixture& fixture) { fixture.scene.post.tonemap = Tonemap::Aces; });
    }

    TEST(Renderer3DPostReleaseTest, AnExposureThatIsNotPositiveKeepsNoTargetOfTheChain) {
        ReleaseFixture f;
        ExpectTargetsToBeGivenBack(f, [](ReleaseFixture& fixture) { fixture.scene.post.exposure = 0.0f; }, [](ReleaseFixture& fixture) { fixture.scene.post.exposure = 1.0f; });
    }

    TEST(Renderer3DPostReleaseTest, ARefusedFloatTargetAfterAResizeKeepsNoTargetOfTheChain) {
        ReleaseFixture f;
        ExpectTargetsToBeGivenBack(
            f,
            [](ReleaseFixture& fixture) {
                fixture.renderer.colorTargetLimit = fixture.renderer.colorTargetsMade;
                fixture.renderer.width = static_cast<float>(kOutputWidth * 2);
            },
            [](ReleaseFixture& fixture) { fixture.renderer.colorTargetLimit = std::numeric_limits<uint32_t>::max(); });
    }

}  // namespace BECore::Tests
