#include <BECore/Renderer/Render3D/InstanceBatches.h>
#include <BECore/Renderer/Render3D/LodFade.h>
#include <BECore/Renderer/Render3D/Renderer3D.h>
#include <Common/AllocCheck.h>
#include <Common/RecordingGpuDevice.h>
#include <Common/RecordingRenderer.h>
#include <gtest/gtest.h>
#include <limits>

namespace BECore::Tests {

    namespace {

        constexpr uint32_t kOutputSide = 64;
        constexpr uint32_t kShadowResolution = 256;
        constexpr uint32_t kPatternSide = 4;
        // Two places in front of the camera of a Camera3D, told apart by x
        constexpr float kIncoming = -0.5f;
        constexpr float kOutgoing = 0.5f;

        struct FadeFixture {
            FadeFixture() : device(New<RecordingGpuDevice>()) {
                renderer.width = static_cast<float>(kOutputSide);
                renderer.height = static_cast<float>(kOutputSide);
                renderer.SetGpuDevice(device);
                cube = Mesh::Create(*device, MakeUnitCube());
                Vector<SkinnedVertex3D> vertices(3);
                const Array<uint32_t, 3> indices{0, 1, 2};
                skinned = Mesh::CreateSkinned(*device, {vertices.data(), vertices.size()}, {indices.data(), indices.size()});
            }

            MeshInstance& Add(float x, float fade, const Material& material = {}) {
                scene.instances.push_back(MeshInstance{cube.Get(), material, Mat4::Translation(Vec3{x, 0.0f, 0.0f})});
                scene.instances.back().fade = fade;
                return scene.instances.back();
            }

            /// Two instances that fade by @p share and -@p share, as the two levels of one model do
            void AddPair(float share) {
                Add(kIncoming, share);
                Add(kOutgoing, -share);
            }

            void Render() {
                device->commands.clear();
                device->draws.clear();
                device->NewFrame();
                const std::expected<void, String> rendered = renderer3D.Render(renderer, scene, PassDesc{});
                EXPECT_TRUE(rendered.has_value()) << (rendered ? "" : rendered.error().c_str());
                EXPECT_TRUE(device->errors.empty()) << device->errors.front().c_str();
            }

            /// The x of each instance the draws of the shader @p shader take, in order
            [[nodiscard]] Vector<float> PlacesDrawnBy(ShaderId shader) const {
                Vector<float> places;
                for (const RecordedDraw& draw : device->draws) {
                    if (draw.pipeline->GetDesc().shader != shader) {
                        continue;
                    }
                    for (uint32_t i = 0; i < draw.instanceCount; ++i) {
                        places.push_back(draw.InstanceAs<InstanceData>(i).model.TransformPoint({}).x);
                    }
                }
                return places;
            }

            [[nodiscard]] Span<const MeshInstance> List() const {
                return {scene.instances.data(), scene.instances.size()};
            }

            RecordingRenderer renderer;
            IntrusivePtr<RecordingGpuDevice> device;
            IntrusivePtr<Mesh> cube;
            IntrusivePtr<Mesh> skinned;
            Mat4 pose = Mat4::Identity();
            Scene3D scene;
            Renderer3D renderer3D;
        };

        /// How many of the two keep each value of the screen pattern
        void ExpectOneKeeperOfEveryPixel(const InstanceData& a, const InstanceData& b) {
            const LodFadeShares first = DecodeInstanceFade(a.pbr.w);
            const LodFadeShares second = DecodeInstanceFade(b.pbr.w);
            for (uint32_t y = 0; y < kPatternSide; ++y) {
                for (uint32_t x = 0; x < kPatternSide; ++x) {
                    const float noise = LodFadeNoise(x, y);
                    EXPECT_NE(first.Keeps(noise), second.Keeps(noise)) << x << " " << y;
                }
            }
        }

    }  // namespace

    TEST(Renderer3DFadeTest, APairIsOneSurfaceDrawWhoseDataSharesThePixelsBetweenThem) {
        FadeFixture f;
        f.AddPair(0.3f);
        f.Add(0.0f, 0.0f);
        InstanceBatches batches;
        batches.Build(f.List());

        ASSERT_EQ(batches.LitDraws().size(), 2u);
        const InstanceBatch& faded = batches.LitDraws()[0];
        EXPECT_TRUE(faded.fades && faded.surface);
        EXPECT_EQ(faded.instanceCount, 2u);
        const InstanceBatch& solid = batches.LitDraws()[1];
        EXPECT_FALSE(solid.fades || solid.surface);
        ExpectOneKeeperOfEveryPixel(batches.Instances()[0], batches.Instances()[1]);
        EXPECT_LT(batches.Instances()[0].pbr.w, 0.0f);
        EXPECT_FLOAT_EQ(batches.Instances()[2].pbr.w, 0.0f);
        // Both pass the shadow map in one draw with the solid one, which needs no fade shader
        ASSERT_EQ(batches.ShadowDraws().size(), 1u);
        EXPECT_FALSE(batches.ShadowDraws()[0].fades);
    }

    TEST(Renderer3DFadeTest, TheFadeShaderDrawsAPairWithNoBordersInTheDrawBlock) {
        FadeFixture f;
        f.AddPair(0.3f);
        f.Render();

        ASSERT_EQ(f.device->draws.size(), 1u);
        EXPECT_EQ(f.device->draws[0].pipeline->GetDesc().shader, ShaderIds::lit3DSurfaceFadeInstanced);
        EXPECT_EQ(f.device->draws[0].ConstantsAs<LodFadeConstants>(ConstantsSlot::Draw).borders, Vec4{});
    }

    TEST(Renderer3DFadeTest, TheShadowMapTakesTheSideWithTheLargerShareAlone) {
        struct Case {
            float share;
            float caster;
        };
        for (const bool culling : {true, false}) {
            for (const Case test : {Case{0.7f, kIncoming}, Case{0.5f, kIncoming}, Case{0.3f, kOutgoing}}) {
                SCOPED_TRACE(test.share);
                SCOPED_TRACE(culling);
                FadeFixture f;
                f.renderer3D.SetCullingEnabled(culling);
                f.scene.light.shadow = DirectionalShadow{.radius = 4.0f, .resolution = kShadowResolution};
                f.AddPair(test.share);
                f.Render();

                EXPECT_EQ(f.PlacesDrawnBy(ShaderIds::shadowDepth3DInstanced), (Vector<float>{test.caster}));
                EXPECT_EQ(f.PlacesDrawnBy(ShaderIds::lit3DSurfaceShadowedFadeInstanced), (Vector<float>{kIncoming, kOutgoing}));
            }
        }
    }

    TEST(Renderer3DFadeTest, ASkinnedInstanceFadesWithItsOwnShaderAndNoDrawBlock) {
        FadeFixture f;
        f.scene.light.shadow = DirectionalShadow{.radius = 4.0f, .resolution = kShadowResolution};
        f.scene.instances.push_back(MeshInstance{f.skinned.Get(), Material{.doubleSided = true}, Mat4::Identity(), {&f.pose, 1}});
        f.scene.instances.back().fade = 0.75f;
        f.Render();

        ASSERT_EQ(f.device->draws.size(), 2u);
        EXPECT_EQ(f.device->draws[0].pipeline->GetDesc().shader, ShaderIds::shadowDepth3DSkinned);
        EXPECT_EQ(f.device->draws[1].pipeline->GetDesc().shader, ShaderIds::lit3DSkinnedShadowedFade);
        EXPECT_EQ(f.device->draws[1].pipeline->GetDesc().cullMode, CullMode::None);
        EXPECT_FLOAT_EQ(DecodeInstanceFade(f.device->draws[1].InstanceAs<InstanceData>(0).pbr.w).in, 0.75f);
    }

    TEST(Renderer3DFadeTest, AValueThatIsNoNumberOrZeroLeavesTheInstanceSolidAndOneBeyondOneIsTheEnd) {
        FadeFixture f;
        f.Add(0.0f, std::numeric_limits<float>::quiet_NaN());
        f.Add(1.0f, std::numeric_limits<float>::infinity());
        InstanceBatches batches;
        batches.Build(f.List());
        ASSERT_EQ(batches.LitDraws().size(), 1u);
        EXPECT_FALSE(batches.LitDraws()[0].fades || batches.LitDraws()[0].surface);
        EXPECT_FLOAT_EQ(batches.Instances()[0].pbr.w, 0.0f);
        EXPECT_FLOAT_EQ(batches.Instances()[1].pbr.w, 0.0f);

        f.scene.instances[0].fade = 7.0f;
        f.scene.instances[1].fade = -7.0f;
        batches.Build(f.List());
        EXPECT_FLOAT_EQ(DecodeInstanceFade(batches.Instances()[0].pbr.w).in, 1.0f);
        EXPECT_FLOAT_EQ(DecodeInstanceFade(batches.Instances()[1].pbr.w).out, 1.0f);
    }

    TEST(Renderer3DFadeTest, AFadeThatMovesWithinAFrameOfTheSameListAllocatesNothing) {
        FadeFixture f;
        f.AddPair(0.3f);
        f.Add(0.0f, 0.0f);
        InstanceBatches batches;
        const Array<uint8_t, 3> visibility{InstanceBatches::PassesOf(f.scene.instances[0], true), InstanceBatches::PassesOf(f.scene.instances[1], true),
                                           InstanceBatches::PassesOf(f.scene.instances[2], true)};
        batches.Build(f.List(), {visibility.data(), visibility.size()});
        f.scene.instances[0].fade = 0.4f;
        f.scene.instances[1].fade = -0.4f;

        ExpectNoAllocations([&] { EXPECT_FALSE(batches.Build(f.List(), {visibility.data(), visibility.size()})); });

        EXPECT_FLOAT_EQ(DecodeInstanceFade(batches.Instances()[0].pbr.w).in, 0.4f);
    }

}  // namespace BECore::Tests
