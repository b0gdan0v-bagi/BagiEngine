#pragma once

// The pictures of what plants ask of Renderer3D: cut-out shadows, light through a leaf and the bend of the wind. The tests of the backends call them, as those of GpuShadowCases.h: every case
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
    inline constexpr float kTranslucency = 0.6f;
    inline const Color kLeafTint{200, 230, 120, 255};

    inline constexpr float kPostWidth = 0.4f;
    inline constexpr float kPostHeight = 2.0f;
    inline constexpr float kPostLean = 0.5f;                           // at a strength of 1, as a share of its height
    inline constexpr float kPostBend = kPostLean / kPostHeight;        // per metre
    inline constexpr float kPostReach = kPostLean * kPostHeight;       // how far its top moves
    inline constexpr float kShadowHeightSample = 0.85f * kPostHeight;  // of the point whose shadow is judged
    inline constexpr float kBaseSample = 0.2f;                         // height of the sample that stays with the root
    inline const Vec3 kPostLight{0.0f, -1.0f, 0.8f};                   // toward the camera's side of the post, so that its shadow is not behind it

    /// A square of side `2 * half` in the XZ plane around the origin, its front up or down, u toward +X and v toward +Z
    inline MeshData FlatSquare(float half, bool facesUp = true) {
        const Vec3 normal{0.0f, facesUp ? 1.0f : -1.0f, 0.0f};
        MeshData data;
        data.vertices = {
            {{-half, 0.0f, half}, normal, {0.0f, 1.0f}}, {{half, 0.0f, half}, normal, {1.0f, 1.0f}}, {{half, 0.0f, -half}, normal, {1.0f, 0.0f}}, {{-half, 0.0f, -half}, normal, {0.0f, 0.0f}}};
        data.indices = facesUp ? Vector<uint32_t>{0, 1, 2, 0, 2, 3} : Vector<uint32_t>{0, 2, 1, 0, 3, 2};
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

    /// The colour of a surface of @p tint seen from above with the sun below it, @p translucency of which passes through
    inline Color BackLit(const Scene3D& scene, const Color& tint, float translucency, const Vec3& point) {
        const Vec3 up{0.0f, 1.0f, 0.0f};
        const Vec3 toViewer = (scene.camera.position - point).Normalized();
        const Vec3 toLight = -scene.light.direction.Normalized();
        const float passed = translucency * std::max(0.0f, -Dot(up, toLight));
        const float ambientSpecular = GpuLook::AmbientSpecular(up, toViewer);
        const Vec4 surface = ColorToLinear(tint);
        const Vec4 light = ColorToLinear(scene.light.color) * scene.light.intensity;
        const Vec4 ambient = ColorToLinear(scene.ambient.color) * scene.ambient.intensity;
        const auto channel = [&](float albedo, float sun, float around) { return LinearToSrgb(albedo * (around + sun * passed) + around * ambientSpecular); };
        return {channel(surface.x, light.x, ambient.x), channel(surface.y, light.y, ambient.y), channel(surface.z, light.z, ambient.z), 255};
    }

    /// A two-sided leaf with the sun behind it shows the share of it that passes through, whichever of its sides the camera sees, and does not
    /// shadow itself; with no translucency it is dark, and with the sun in front the translucency changes nothing
    inline void ExpectALeafToPassTheSunThrough(IRenderer& backend) {
        IGpuDevice* device = backend.GetGpuDevice();
        ASSERT_NE(device, nullptr);
        LeafScene leaf(backend);
        ASSERT_TRUE(leaf.square && leaf.texture);
        const IntrusivePtr<Mesh> turned = Mesh::Create(*device, FlatSquare(kLeafHalf, false), "turnedLeaf"_intern);
        ASSERT_TRUE(turned);
        leaf.scene.instances.clear();  // the floor would stand between the leaf and a sun below it
        const Vec3 point = kLeafCenter + Vec3{-kSampleAcross, 0.0f, 0.0f};

        Material material = leaf.Leaf();
        material.tint = kLeafTint;
        material.doubleSided = true;
        for (const uint32_t cascades : {0u, 2u}) {
            leaf.scene.light.shadow->cascades = cascades;
            leaf.scene.light.shadow->distance = kCascadeDistance;
            for (const bool frontSeen : {true, false}) {
                for (const float translucency : {0.0f, kTranslucency}) {
                    SCOPED_TRACE(::testing::Message() << (frontSeen ? "its front, " : "its back, ") << "translucency " << translucency << ", " << cascades << " cascades");
                    material.translucency = translucency;
                    leaf.scene.instances = {MeshInstance{frontSeen ? leaf.square.Get() : turned.Get(), material, Mat4::Translation(kLeafCenter)}};

                    leaf.scene.light.direction = Vec3{0.3f, 1.0f, 0.0f};
                    leaf.ExpectAt(leaf.Capture(backend), point, BackLit(leaf.scene, kLeafTint, translucency, point));

                    leaf.scene.light.direction = Vec3{0.3f, -1.0f, 0.0f};
                    leaf.ExpectAt(leaf.Capture(backend), point, GpuShadow::Surface(leaf.scene, Vec3{0.0f, 1.0f, 0.0f}, kLeafTint, true, point));
                }
            }
        }
    }

    /// The floor of GpuShadow::FloorScene with a thin post on it that is a copy of a set and leans in a wind toward +X
    struct PostScene : GpuShadow::FloorScene {
        explicit PostScene(IRenderer& backend) : GpuShadow::FloorScene(backend), device(backend.GetGpuDevice()) {
            scene.instances.pop_back();
            scene.light.direction = kPostLight;
            scene.wind = Wind3D{.strength = 0.0f, .gusts = 0.0f};
        }

        /// Puts a post of @p material at each of @p roots, with its turn of the sway, as the one set of the scene; @p bend 0 leaves them rigid
        void Plant(const Material& material, std::initializer_list<Vec4> roots, float bend = kPostBend) {
            Vector<InstanceData> data;
            constexpr float kFar = std::numeric_limits<float>::max();
            Aabb around{Vec3{kFar, kFar, kFar}, Vec3{-kFar, -kFar, -kFar}};
            const Vec3 half{0.5f * kPostWidth, 0.5f * kPostHeight, 0.5f * kPostWidth};
            for (const Vec4& root : roots) {
                const Vec3 foot{root.x, root.y, root.z};
                const Vec3 center = foot + Vec3{0.0f, half.y, 0.0f};
                const Mat4 model = Mat4::Translation(center) * Mat4::Scale(Vec3{kPostWidth, kPostHeight, kPostWidth});
                data.push_back(InstanceBatches::MakeData(MeshInstance{cube.Get(), material, model}));
                InstanceBatches::Bend(data.back(), bend, foot, root.w);
                around.Extend(Aabb{center - half, center + half});
            }
            const auto bytes = static_cast<uint32_t>(data.size() * sizeof(InstanceData));
            buffer = device->CreateBuffer({BufferUsage::Vertex, bytes, "VegetationCases"_intern}, {reinterpret_cast<const std::byte*>(data.data()), bytes});
            EXPECT_TRUE(buffer);
            group = InstanceGroup{.bounds = around, .count = static_cast<uint32_t>(data.size()), .sway = bend > 0.0f ? kPostReach : 0.0f};
            scene.instanceSets = {InstanceSet{cube.Get(), material, buffer.Get(), {&group, 1}, 1.0f, kCascadeDistance}};
        }

        /// The floor that shows where the camera sees @p point, when nothing stands there
        [[nodiscard]] Vec3 Behind(const Vec3& point) const {
            const Vec3 ray = point - scene.camera.position;
            return scene.camera.position + ray * (scene.camera.position.y / -ray.y);
        }

        /// Whether the top of a post is seen at @p top, else the lit floor behind it
        void ExpectTop(const PixelBuffer& image, const Vec3& top, bool there) const {
            ExpectAt(image, top, there ? GpuShadow::Surface(scene, Vec3{0.0f, 1.0f, 0.0f}, GpuShadow::kCubeTint, true, top) : FloorAt(Behind(top), true));
        }

        IGpuDevice* device = nullptr;
        IntrusivePtr<IGpuBuffer> buffer;
        InstanceGroup group;
    };

    /// The wind leans a copy that bends downwind from its root, its shadow with it, in every surface it may have: the plain one, the two-sided
    /// one and the cut-out one. Without strength the picture is that of a rigid copy, and the same time gives the same picture
    inline void ExpectTheWindToBendAPostAndItsShadow(IRenderer& backend) {
        ASSERT_NE(backend.GetGpuDevice(), nullptr);
        PostScene post(backend);
        const Material plain{{}, GpuShadow::kCubeTint};
        Material twoSided = plain;
        twoSided.doubleSided = true;
        Material cutout = plain;
        cutout.alphaCutoff = kCutoff;

        const Vec3 foot{};
        const Vec3 top = foot + Vec3{0.0f, kPostHeight, 0.0f};
        const Vec3 leaned = top + Vec3{kPostReach, 0.0f, 0.0f};
        // The front face near the ground, which a post that moved as a whole would leave
        const Vec3 base = foot + Vec3{0.0f, kBaseSample, 0.5f * kPostWidth};

        struct Setting {
            const char* name;
            Material material;
        };
        for (const Setting& setting : {Setting{"plain", plain}, Setting{"two-sided", twoSided}, Setting{"cut-out", cutout}}) {
            for (const Optional<uint32_t> cascades : {Optional<uint32_t>{}, Optional<uint32_t>{0u}, Optional<uint32_t>{2u}}) {
                SCOPED_TRACE(::testing::Message() << setting.name << ", " << (cascades ? static_cast<int>(*cascades) : -1) << " cascades (-1: no shadow)");
                post.scene.light.shadow =
                    cascades ? Optional<DirectionalShadow>(DirectionalShadow{
                                   .center = GpuShadow::kCovered, .radius = GpuShadow::kCoveredRadius, .resolution = GpuShadow::kSceneMapSize, .cascades = *cascades, .distance = kCascadeDistance})
                             : Optional<DirectionalShadow>{};
                post.Plant(setting.material, {Vec4{foot, 0.0f}}, 0.0f);
                post.scene.wind.strength = 1.0f;
                const PixelBuffer rigid = post.Capture(backend);

                post.Plant(setting.material, {Vec4{foot, 0.0f}});
                post.scene.wind.strength = 0.0f;
                const PixelBuffer still = post.Capture(backend);
                EXPECT_EQ(still.rgba, rigid.rgba) << "a wind of no strength moves nothing";

                post.scene.wind.strength = 1.0f;
                const PixelBuffer blown = post.Capture(backend);
                EXPECT_EQ(post.Capture(backend).rgba, blown.rgba) << "the same time gives the same picture";

                post.ExpectTop(still, top, true);
                post.ExpectTop(still, leaned, false);
                post.ExpectTop(blown, leaned, true);
                post.ExpectTop(blown, top, false);
                const Color front = GpuShadow::Surface(post.scene, Vec3{0.0f, 0.0f, 1.0f}, GpuShadow::kCubeTint, true, base);
                post.ExpectAt(still, base, front);
                post.ExpectAt(blown, base, front);

                // Where the light through a high point of the upright post and of the leaning one meets the floor
                const Vec3 high = foot + Vec3{0.0f, kShadowHeightSample, 0.0f};
                const Vec3 upright = post.OnFloor(high);
                const float share = kShadowHeightSample / kPostHeight;
                const Vec3 leaning = post.OnFloor(high + Vec3{kPostReach * share, 0.0f, 0.0f});
                const bool shadowed = cascades.has_value();
                post.ExpectAt(still, upright, post.FloorAt(upright, !shadowed));
                post.ExpectAt(still, leaning, post.FloorAt(leaning, true));
                post.ExpectAt(blown, upright, post.FloorAt(upright, true));
                post.ExpectAt(blown, leaning, post.FloorAt(leaning, !shadowed));
            }
        }
    }

    /// Two copies of one set sway each by its own phase
    inline void ExpectTwoPhasesToLeanUnalike(IRenderer& backend) {
        ASSERT_NE(backend.GetGpuDevice(), nullptr);
        PostScene post(backend);
        post.scene.light.shadow = std::nullopt;
        constexpr float kAside = 0.6f;
        // At time 0 a quarter and three quarters of a turn are the two ends of the sway
        post.Plant(Material{{}, GpuShadow::kCubeTint}, {Vec4{0.0f, 0.0f, -kAside, 0.25f}, Vec4{0.0f, 0.0f, kAside, 0.75f}});
        post.scene.wind.strength = 1.0f;
        const PixelBuffer image = post.Capture(backend);

        const float far = kPostReach * (1.0f + kWindSwayShare);
        const float near = kPostReach * (1.0f - kWindSwayShare);
        post.ExpectTop(image, Vec3{far, kPostHeight, -kAside}, true);
        post.ExpectTop(image, Vec3{near, kPostHeight, -kAside}, false);
        post.ExpectTop(image, Vec3{near, kPostHeight, kAside}, true);
        post.ExpectTop(image, Vec3{far, kPostHeight, kAside}, false);
    }

}  // namespace BECore::Tests::GpuVegetation
