#pragma once

// The pictures of what plants ask of Renderer3D: cut-out shadows. The tests of the backends call them, as those of GpuShadowCases.h: every case
// takes a started backend with a back buffer of GpuShadow::kSceneWidth x kSceneHeight.

#include <BECore/Renderer/Render3D/InstanceBatches.h>
#include <BECore/Renderer/Render3D/InstanceSet.h>
#include <Common/GpuShadowCases.h>

namespace BECore::Tests::GpuVegetation {

    inline constexpr float kLeafHalf = 0.8f;
    inline const Vec3 kLeafCenter{-1.0f, 1.5f, 0.3f};
    inline constexpr uint32_t kLeafTextureSide = 4;
    inline constexpr float kCutoff = 0.5f;
    inline constexpr uint8_t kThinAlpha = 100;    // of the texels of the right half, below the cutoff
    inline constexpr uint8_t kFaintTint = 120;    // an alpha that takes the opaque half below the cutoff too
    inline constexpr float kSampleAcross = 0.4f;  // from the middle of the leaf to a sample, toward each half
    inline constexpr float kSampleBehind = 0.2f;  // toward +Z, where the leaf does not hide the floor from the camera
    inline constexpr float kCascadeDistance = 16.0f;

    /// A square of side `2 * half` in the XZ plane around the origin, facing up, u toward +X and v toward +Z
    inline MeshData FlatSquare(float half) {
        const Vec3 up{0.0f, 1.0f, 0.0f};
        MeshData data;
        data.vertices = {{{-half, 0.0f, half}, up, {0.0f, 1.0f}}, {{half, 0.0f, half}, up, {1.0f, 1.0f}}, {{half, 0.0f, -half}, up, {1.0f, 0.0f}}, {{-half, 0.0f, -half}, up, {0.0f, 0.0f}}};
        data.indices = {0, 1, 2, 0, 2, 3};
        return data;
    }

    /// The floor of GpuShadow::FloorScene under a slanting light, and above it a square whose texture is opaque on its -X half and thin on the
    /// other
    struct LeafScene : GpuShadow::FloorScene {
        explicit LeafScene(IRenderer& backend) : GpuShadow::FloorScene(backend) {
            scene.instances.pop_back();
            scene.light.direction = Vec3{1.0f, -1.0f, 0.0f};
            if (IGpuDevice* device = backend.GetGpuDevice()) {
                square = Mesh::Create(*device, FlatSquare(kLeafHalf), "leaf"_intern);
            }
            EXPECT_TRUE(square);
            Vector<uint8_t> pixels;
            for (uint32_t i = 0; i < kLeafTextureSide * kLeafTextureSide; ++i) {
                const bool opaque = i % kLeafTextureSide < kLeafTextureSide / 2;
                pixels.insert(pixels.end(), {255, 255, 255, opaque ? uint8_t{255} : kThinAlpha});
            }
            texture = backend.CreateTexture(pixels.data(), kLeafTextureSide, kLeafTextureSide, TextureMips::None());
            EXPECT_TRUE(texture);
        }

        [[nodiscard]] Material Leaf() const {
            return Material{.texture = texture, .alphaCutoff = kCutoff};
        }

        /// Whether the floor under the two halves of the square, as the light throws them, is in shadow
        void ExpectShadowOfHalves(const PixelBuffer& image, bool left, bool right) const {
            for (const bool isLeft : {true, false}) {
                SCOPED_TRACE(isLeft ? "under the opaque half" : "under the thin half");
                const Vec3 under = OnFloor(kLeafCenter + Vec3{isLeft ? -kSampleAcross : kSampleAcross, 0.0f, kSampleBehind});
                ExpectAt(image, under, FloorAt(under, !(isLeft ? left : right)));
            }
        }

        IntrusivePtr<Mesh> square;
        IntrusivePtr<ITexture> texture;
    };

    /// A cutout shadows only where its texel alpha times its tint's alpha reaches the cutoff, as a mesh instance and as a copy of a set, with one
    /// shadow map and with cascades
    inline void ExpectACutoutToCastACutOutShadow(IRenderer& backend) {
        IGpuDevice* device = backend.GetGpuDevice();
        ASSERT_NE(device, nullptr);
        LeafScene leaf(backend);
        ASSERT_TRUE(leaf.square && leaf.texture);

        struct Setting {
            const char* name;
            Material material;
            bool leftCasts;
            bool rightCasts;
        };
        Material solid = leaf.Leaf();
        solid.alphaCutoff = 0.0f;
        Material faint = leaf.Leaf();
        faint.tint.a = kFaintTint;
        Material opaquePart = leaf.Leaf();
        opaquePart.uvRect = {0.0f, 0.0f, 0.5f, 1.0f};
        Material thinPart = leaf.Leaf();
        thinPart.uvRect = {0.5f, 0.0f, 0.5f, 1.0f};
        const Array<Setting, 5> settings{Setting{"a cutout", leaf.Leaf(), true, false}, Setting{"no cutoff", solid, true, true}, Setting{"a faint tint", faint, false, false},
                                         Setting{"the opaque part of the texture", opaquePart, true, true}, Setting{"the thin part of the texture", thinPart, false, false}};

        for (const bool asSet : {false, true}) {
            for (const uint32_t cascades : {0u, 2u}) {
                leaf.scene.light.shadow->cascades = cascades;
                leaf.scene.light.shadow->distance = kCascadeDistance;
                for (const Setting& setting : settings) {
                    SCOPED_TRACE(::testing::Message() << setting.name << (asSet ? ", a copy of a set, " : ", a mesh instance, ") << cascades << " cascades");
                    const MeshInstance instance{leaf.square.Get(), setting.material, Mat4::Translation(kLeafCenter)};
                    const InstanceData data = InstanceBatches::MakeData(instance);
                    const Vec3 half{kLeafHalf, 0.0f, kLeafHalf};
                    const InstanceGroup group{Aabb{kLeafCenter - half, kLeafCenter + half}, 0, 1};
                    const IntrusivePtr<IGpuBuffer> buffer = device->CreateBuffer({BufferUsage::Vertex, sizeof(data), "VegetationCases"_intern}, BytesOf(data));
                    ASSERT_TRUE(buffer);
                    leaf.scene.instances.resize(1);  // the floor
                    leaf.scene.instanceSets.clear();
                    if (asSet) {
                        leaf.scene.instanceSets.push_back(InstanceSet{leaf.square.Get(), setting.material, buffer.Get(), {&group, 1}, 1.0f, kCascadeDistance});
                    } else {
                        leaf.scene.instances.push_back(instance);
                    }
                    leaf.ExpectShadowOfHalves(leaf.Capture(backend), setting.leftCasts, setting.rightCasts);
                }
            }
        }
    }

}  // namespace BECore::Tests::GpuVegetation
