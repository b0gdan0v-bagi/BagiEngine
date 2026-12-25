#include <BECore/Renderer/Render3D/InstanceBatches.h>
#include <BECore/Renderer/Render3D/Renderer3D.h>
#include <Common/AllocCheck.h>
#include <Common/RecordingGpuDevice.h>
#include <Common/RecordingRenderer.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr uint32_t kOutputSide = 64;
        constexpr float kCutoff = 0.5f;

        /// A cube of the scene per material added, and on request a set of one copy, under a light that casts
        struct CutoutFixture {
            CutoutFixture() : device(New<RecordingGpuDevice>()) {
                renderer.width = static_cast<float>(kOutputSide);
                renderer.height = static_cast<float>(kOutputSide);
                renderer.SetGpuDevice(device);
                cube = Mesh::Create(*device, MakeUnitCube());
                bark = New<RecordedTexture>(Vector<uint8_t>(4, 255), 1u, 1u);
                leaves = New<RecordedTexture>(Vector<uint8_t>(4, 255), 1u, 1u);
                scene.light.shadow = DirectionalShadow{};
            }

            void Add(const Material& material) {
                scene.instances.push_back(MeshInstance{cube.Get(), material, Mat4::Identity()});
            }

            void AddSet(const Material& material) {
                const InstanceData data = InstanceBatches::MakeData(MeshInstance{cube.Get(), material, Mat4::Identity()});
                buffer = device->CreateBuffer({BufferUsage::Vertex, sizeof(data), {}}, {reinterpret_cast<const std::byte*>(&data), sizeof(data)});
                group = InstanceGroup{Aabb{Vec3{-0.5f, -0.5f, -0.5f}, Vec3{0.5f, 0.5f, 0.5f}}, 0, 1};
                scene.instanceSets.push_back(InstanceSet{cube.Get(), material, buffer.Get(), {&group, 1}, 1.0f, 100.0f});
            }

            void Render() {
                device->draws.clear();
                const std::expected<void, String> rendered = renderer3D.Render(renderer, scene, PassDesc{});
                EXPECT_TRUE(rendered.has_value()) << (rendered ? "" : rendered.error().c_str());
                EXPECT_TRUE(device->errors.empty()) << (device->errors.empty() ? "" : device->errors.front().c_str());
            }

            /// The draws of the shadow map, in order
            [[nodiscard]] Vector<const RecordedDraw*> Casters() const {
                Vector<const RecordedDraw*> casters;
                for (const RecordedDraw& draw : device->draws) {
                    if (!draw.pipeline->GetDesc().colorAttachment) {
                        casters.push_back(&draw);
                    }
                }
                return casters;
            }

            RecordingRenderer renderer;
            IntrusivePtr<RecordingGpuDevice> device;
            IntrusivePtr<Mesh> cube;
            IntrusivePtr<ITexture> bark;
            IntrusivePtr<ITexture> leaves;
            IntrusivePtr<IGpuBuffer> buffer;
            InstanceGroup group;
            Scene3D scene;
            Renderer3D renderer3D;
        };

    }  // namespace

    TEST(Renderer3DCutoutShadowTest, ACutOutCasterBindsItsTextureAndTheSolidOnesStayOneDraw) {
        CutoutFixture f;
        f.Add(Material{.texture = f.bark});
        f.Add(Material{.texture = f.leaves, .alphaCutoff = kCutoff});
        f.Add(Material{});
        f.Add(Material{.alphaCutoff = kCutoff});
        f.Add(Material{.texture = f.leaves, .alphaCutoff = kCutoff, .doubleSided = true});
        f.Render();

        const Vector<const RecordedDraw*> casters = f.Casters();
        ASSERT_EQ(casters.size(), 4u);
        EXPECT_EQ(casters[0]->pipeline->GetDesc().shader, ShaderIds::shadowDepth3DInstanced);
        EXPECT_EQ(casters[0]->instanceCount, 2u);
        for (size_t i = 1; i < casters.size(); ++i) {
            SCOPED_TRACE(i);
            EXPECT_EQ(casters[i]->pipeline->GetDesc().shader, ShaderIds::shadowDepth3DCutoutInstanced);
            EXPECT_EQ(casters[i]->instanceCount, 1u);
        }
        EXPECT_EQ(casters[1]->textures[0], f.leaves.Get());
        // A cutout with no texture is cut by the white one, so by the tint's alpha alone
        ASSERT_NE(casters[2]->textures[0], nullptr);
        EXPECT_NE(casters[2]->textures[0], f.leaves.Get());
        EXPECT_NE(casters[2]->textures[0], f.bark.Get());
        EXPECT_EQ(casters[3]->textures[0], f.leaves.Get());
        EXPECT_EQ(casters[1]->pipeline->GetDesc().cullMode, CullMode::Back);
        EXPECT_EQ(casters[3]->pipeline->GetDesc().cullMode, CullMode::None);
    }

    TEST(Renderer3DCutoutShadowTest, ACutOutSetCastsWithItsTexture) {
        CutoutFixture f;
        f.Add(Material{.texture = f.bark});
        f.AddSet(Material{.texture = f.leaves, .alphaCutoff = kCutoff});
        f.Render();

        const Vector<const RecordedDraw*> casters = f.Casters();
        ASSERT_EQ(casters.size(), 2u);
        const RecordedDraw& set = casters[0]->instanceBuffer != nullptr ? *casters[0] : *casters[1];
        EXPECT_EQ(set.instanceBuffer, f.buffer.Get());
        EXPECT_EQ(set.pipeline->GetDesc().shader, ShaderIds::shadowDepth3DCutoutInstanced);
        EXPECT_EQ(set.textures[0], f.leaves.Get());
    }

    TEST(Renderer3DCutoutShadowTest, AWarmFrameOfCutoutsAllocatesNothing) {
        CutoutFixture f;
        f.Add(Material{.texture = f.leaves, .alphaCutoff = kCutoff});
        f.AddSet(Material{.texture = f.leaves, .alphaCutoff = kCutoff});
        const IntrusivePtr<QuietFrameDevice> quiet = New<QuietFrameDevice>();
        f.renderer.SetGpuDevice(quiet);
        const PassDesc base;
        ASSERT_TRUE(f.renderer3D.Render(f.renderer, f.scene, base).has_value());

        ExpectNoAllocations([&] { EXPECT_TRUE(f.renderer3D.Render(f.renderer, f.scene, base).has_value()); });
    }

}  // namespace BECore::Tests
