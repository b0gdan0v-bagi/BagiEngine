#pragma once

// The cases of the surface shaders (normal map, alpha cutout, back faces) with the caller's own draws, run by both GPU backends

#include <Common/GpuInstancingCases.h>
#include <numbers>

namespace BECore::Tests::GpuPass {

    constexpr float kSurfaceAmbient = 0.1f;
    constexpr float kSurfaceLight = 0.8f;
    constexpr uint32_t kSurfaceMapSide = 16;

    // Texels of a normal map as glTF stores them (red to increasing u, green to decreasing v): leaning most of the way to one of the two
    inline const Color kLeaningRed{230, 128, 204, 255};
    inline const Color kLeaningGreen{128, 230, 204, 255};

    /// The vector a texel of a normal map stands for, not of unit length
    inline Vec3 DecodeNormalTexel(const Color& texel) {
        constexpr float kByteMax = 255.0f;
        return {static_cast<float>(texel.r) / kByteMax * 2.0f - 1.0f, static_cast<float>(texel.g) / kByteMax * 2.0f - 1.0f, static_cast<float>(texel.b) / kByteMax * 2.0f - 1.0f};
    }

    /// What a white surface of the unit normal @p normal shows in the light that comes from @p toLight
    inline Color ShadeOf(const Vec3& normal, const Vec3& toLight) {
        return Lit(kUntinted, kUntinted, kSurfaceAmbient + kSurfaceLight * LambertTerm(normal, toLight), Specular(kSurfaceAmbient, kSurfaceLight, normal, toLight));
    }

    /// Draws surface instances through the device, unshadowed or shadowed. Positions are the world and the clip space at once; the shadow map
    /// of the shadowed form holds nothing, so both forms give the same picture.
    struct SurfacePainter {
        SurfacePainter(IRenderer& backend, bool shadowed, CullMode cull = CullMode::Back) : device(backend.GetGpuDevice()), shadowed(shadowed) {
            if (!device) {
                ADD_FAILURE() << "the backend has no GPU device";
                return;
            }
            PipelineDesc desc = shadowed ? Renderer3D::MakeInstancedSurfaceShadowedLitPipelineDesc() : Renderer3D::MakeInstancedSurfaceLitPipelineDesc();
            desc.cullMode = cull;
            std::expected<IntrusivePtr<IGpuPipeline>, String> made = device->CreatePipeline(desc);
            EXPECT_TRUE(made.has_value()) << made.error().c_str();
            if (made) {
                pipeline = std::move(*made);
            }
            const Array<uint8_t, kPixelChannels> pixel{255, 255, 255, 255};
            white = backend.CreateTexture(pixel.data(), 1, 1);
            depth = device->CreateDepthTexture(kWidth, kHeight);
            map = device->CreateDepthTexture(kSurfaceMapSide, kSurfaceMapSide);
        }

        /// Records the empty shadow map, outside a pass
        void ClearShadowMap() const {
            if (!shadowed) {
                return;
            }
            PassDesc pass;
            pass.colorAttachment = false;
            pass.depth = PassDepth{map.Get(), PassLoadOp::Clear, 1.0f};
            device->BeginPass(pass);
            device->EndPass();
        }

        /// Opens a pass with the pipeline and the textures that do not change between draws
        void Begin() const {
            device->BeginPass(LoadingPass(depth.Get()));
            device->SetPipeline(*pipeline);
            if (shadowed) {
                device->SetDepthTexture(1, *map);
            }
        }

        void LightFrom(const Vec3& toLight) const {
            LitFrameConstants frame;
            frame.shadowed.lit =
                FrameConstants{Mat4::Identity(), Vec4(toLight, 0.0f), Vec4(kSurfaceLight, kSurfaceLight, kSurfaceLight, 1.0f), Vec4(kSurfaceAmbient, kSurfaceAmbient, kSurfaceAmbient, 1.0f)};
            frame.cameraPosition = kFarCameraPosition;
            frame.shadowed.lightViewProjection = Mat4::Identity();
            frame.shadowed.shadowParams = Vec4(1.0f / static_cast<float>(kSurfaceMapSide), 0.0f, 0.0f, 0.0f);
            device->SetConstants(ConstantsSlot::Frame, BytesOf(frame));
        }

        void Draw(const Mesh& mesh, const InstanceData& instance, ITexture& base, ITexture& normals) const {
            const GpuFrameInstances block = device->AddFrameInstances(BytesOf(instance), sizeof(InstanceData));
            device->SetTexture(0, base);
            const uint32_t normalSlot = shadowed ? 2 : 1;
            device->SetTexture(normalSlot, normals);
            for (uint32_t slot = normalSlot + 1; slot <= normalSlot + 3; ++slot) {
                device->SetTexture(slot, *white);  // the metallic-roughness, occlusion and emissive maps: the factors alone
            }
            device->SetTexture(normalSlot + 4, *white);  // the environment's slot: the shader declares it, so a draw that leaves it unbound is dropped
            device->SetTexture(normalSlot + 5, *white);  // the ambient occlusion's, the same
            device->SetVertexBuffer(mesh.GetVertexBuffer());
            device->SetIndexBuffer(mesh.GetIndexBuffer(), Mesh::GetIndexType());
            device->SetFrameInstances(block, 0);
            device->DrawIndexedInstanced(mesh.IndexCount(), 0, 0, 1);
        }

        IGpuDevice* device = nullptr;
        bool shadowed = false;
        IntrusivePtr<IGpuPipeline> pipeline;
        IntrusivePtr<ITexture> white;
        IntrusivePtr<IGpuDepthTexture> depth;
        IntrusivePtr<IGpuDepthTexture> map;
    };

    inline IntrusivePtr<ITexture> MakeFlatDataTexture(IRenderer& backend, const Color& texel) {
        const Array<uint8_t, kPixelChannels> pixel{texel.r, texel.g, texel.b, texel.a};
        return backend.CreateDataTexture(pixel.data(), 1, 1);
    }

    /// A normal map leans the surface towards where its u grows (red) and against where its v grows (green), however the mesh lays its UVs out
    /// and however the instance is turned; a scale of 0 over a white texture is the surface as it is
    inline void ExpectANormalMapToLeanTheSurfaceAlongItsUvs(IRenderer& backend) {
        const IntrusivePtr<ITexture> leaningRed = MakeFlatDataTexture(backend, kLeaningRed);
        const IntrusivePtr<ITexture> leaningGreen = MakeFlatDataTexture(backend, kLeaningGreen);
        const Vec3 red = DecodeNormalTexel(kLeaningRed);
        const Vec3 green = DecodeNormalTexel(kLeaningGreen);
        const Vec3 surface{0.0f, 0.0f, 1.0f};
        // The lights lean to +X, -X, +Y and -Y: a row each
        const Array<Vec3, 4> lights{Vec3{0.6f, 0.0f, 0.8f}, Vec3{-0.6f, 0.0f, 0.8f}, Vec3{0.0f, 0.6f, 0.8f}, Vec3{0.0f, -0.6f, 0.8f}};
        // The columns, with the normal each should show: the quad's u grows to +X and its v to -Y; mirrored, u grows to -X; turned a quarter
        // counter-clockwise, u grows to +Y; at a scale of 0 nothing leans
        const Array<Vec3, 5> normals{red.Normalized(), green.Normalized(), Vec3{-red.x, red.y, red.z}.Normalized(), Vec3{-red.y, red.x, red.z}.Normalized(), surface};
        constexpr uint32_t kColumnPixels = 12;
        constexpr uint32_t kRowPixels = 12;
        constexpr uint32_t kFirstColumn = 8;
        constexpr uint32_t kFirstRow = 6;
        // Square in the world (4 pixels to each side, 3 up and down): a texture stretched along one axis leans less along it
        constexpr float kHalf = 0.125f;

        for (const bool shadowed : {false, true}) {
            SCOPED_TRACE(shadowed ? "shadowed" : "unshadowed");
            const SurfacePainter painter(backend, shadowed);
            ASSERT_TRUE(painter.pipeline);
            ASSERT_TRUE(leaningRed && leaningGreen);
            const IntrusivePtr<Mesh> quad = Mesh::Create(*painter.device, QuadData(-1.0f, -1.0f, 1.0f, 1.0f, 0.0f));
            MeshData mirroredData = QuadData(-1.0f, -1.0f, 1.0f, 1.0f, 0.0f);
            for (Vertex3D& vertex : mirroredData.vertices) {
                vertex.uv.x = 1.0f - vertex.uv.x;
            }
            const IntrusivePtr<Mesh> mirrored = Mesh::Create(*painter.device, mirroredData);

            const PixelBuffer image = CaptureFrame(backend, kBackground, [&] {
                painter.ClearShadowMap();
                painter.Begin();
                for (uint32_t row = 0; row < lights.size(); ++row) {
                    painter.LightFrom(lights[row]);
                    for (uint32_t column = 0; column < normals.size(); ++column) {
                        const float x = static_cast<float>(kFirstColumn + column * kColumnPixels) / (kWidth / 2.0f) - 1.0f;
                        const float y = 1.0f - static_cast<float>(kFirstRow + row * kRowPixels) / (kHeight / 2.0f);
                        const Mat4 turn = column == 3 ? Mat4::RotationZ(std::numbers::pi_v<float> / 2.0f) : Mat4::Identity();
                        InstanceData instance{.model = Mat4::Translation(Vec3{x, y, 0.5f}) * Mat4::Scale(Vec3{kHalf, kHalf, 1.0f}) * turn};
                        instance.params.y = column == 4 ? 0.0f : 1.0f;
                        ITexture& normalMap = column == 1 ? *leaningGreen : column == 4 ? *painter.white : *leaningRed;
                        painter.Draw(column == 2 ? *mirrored : *quad, instance, *painter.white, normalMap);
                    }
                }
                painter.device->EndPass();
            });

            for (uint32_t row = 0; row < lights.size(); ++row) {
                for (uint32_t column = 0; column < normals.size(); ++column) {
                    SCOPED_TRACE(::testing::Message() << "light " << row << ", column " << column);
                    ExpectPixel(image, kFirstColumn + column * kColumnPixels, kFirstRow + row * kRowPixels, ShadeOf(normals[column], lights[row]));
                }
            }
        }
        // The textures are destroyed here, which a GPU still drawing with them does not allow
        backend.WaitIdle();
    }

    /// Under a cutoff nothing is written, neither colour nor depth; what passes it is opaque. The alpha compared is the texel's times the
    /// tint's, and a cutoff of 0 leaves the alpha to blending.
    inline void ExpectACutoutToDropWhatLiesUnderTheCutoff(IRenderer& backend) {
        constexpr uint32_t kSide = 8;
        const Color thin{220, 60, 40, 64};
        const Color solid{40, 180, 60, 200};
        Vector<uint8_t> pixels;
        for (uint32_t y = 0; y < kSide; ++y) {
            for (uint32_t x = 0; x < kSide; ++x) {
                const Color& texel = x < kSide / 2 ? thin : solid;
                for (const uint8_t channel : {texel.r, texel.g, texel.b, texel.a}) {
                    pixels.push_back(channel);
                }
            }
        }
        const IntrusivePtr<ITexture> halves = backend.CreateTexture(pixels.data(), kSide, kSide, TextureMips::None());
        const Vec3 towardsViewer{0.0f, 0.0f, 1.0f};
        const float lightShare = kSurfaceAmbient + kSurfaceLight;

        // What the thin half gives blended over the background in linear light
        const Vec4 under = ColorToLinear(kBackground);
        const Vec4 over = ColorToLinear(thin);
        // The specular is not premultiplied by the alpha: blending takes its share like the rest
        const float specular = Specular(kSurfaceAmbient, kSurfaceLight, towardsViewer, towardsViewer);
        const auto blend = [&](float below, float above) { return LinearToSrgb(below * (1.0f - over.w) + (above * lightShare + specular) * over.w); };
        const Color blended{blend(under.x, over.x), blend(under.y, over.y), blend(under.z, over.z), 255};

        for (const bool shadowed : {false, true}) {
            SCOPED_TRACE(shadowed ? "shadowed" : "unshadowed");
            const SurfacePainter painter(backend, shadowed);
            ASSERT_TRUE(painter.pipeline);
            // Three quads side by side at nearer depth, then one behind all of them
            const IntrusivePtr<Mesh> left = Mesh::Create(*painter.device, QuadData(-0.9f, -0.5f, -0.4f, 0.5f, 0.3f));
            const IntrusivePtr<Mesh> middle = Mesh::Create(*painter.device, QuadData(-0.25f, -0.5f, 0.25f, 0.5f, 0.3f));
            const IntrusivePtr<Mesh> right = Mesh::Create(*painter.device, QuadData(0.4f, -0.5f, 0.9f, 0.5f, 0.3f));
            const IntrusivePtr<Mesh> behind = Mesh::Create(*painter.device, QuadData(-1.0f, -0.5f, 0.25f, 0.5f, 0.7f));

            const PixelBuffer image = CaptureFrame(backend, kBackground, [&] {
                painter.ClearShadowMap();
                painter.Begin();
                painter.LightFrom(towardsViewer);
                InstanceData cut{.model = Mat4::Identity()};
                cut.params.z = 0.5f;
                painter.Draw(*left, cut, *halves, *painter.white);
                InstanceData faded = cut;
                faded.tint.w = 0.5f;
                painter.Draw(*middle, faded, *halves, *painter.white);
                painter.Draw(*right, InstanceData{.model = Mat4::Identity()}, *halves, *painter.white);
                InstanceData back{.model = Mat4::Identity()};
                back.tint = ColorToLinear(kGrey);
                painter.Draw(*behind, back, *painter.white, *painter.white);
                painter.device->EndPass();
            });

            const Color greyBehind = Lit(kUntinted, kGrey, lightShare, specular);
            const Color solidLit = Lit(solid, kUntinted, lightShare, specular);
            // The left quad spans the pixels 3 to 19, its thin half up to 11
            ExpectPixel(image, 7, 24, greyBehind);
            ExpectPixel(image, 15, 24, solidLit);
            // Half the tint's alpha puts the solid half under the cutoff too
            ExpectPixel(image, 28, 24, greyBehind);
            ExpectPixel(image, 36, 24, greyBehind);
            // Without a cutoff
            ExpectPixel(image, 48, 24, blended);
        }
        backend.WaitIdle();
    }

    /// A back face, drawn by a pipeline that culls nothing, is lit with its normal, mapped or not, turned round. The quad is turned half round
    /// about Y, so its normal points away from the side drawn and its u grows to -X.
    inline void ExpectABackFaceToBeLitFromItsOwnSide(IRenderer& backend) {
        const IntrusivePtr<ITexture> leaningRed = MakeFlatDataTexture(backend, kLeaningRed);
        const Vec3 red = DecodeNormalTexel(kLeaningRed);
        const Vec3 turnedRound{0.0f, 0.0f, 1.0f};
        const Vec3 mappedTurnedRound = Vec3{red.x, -red.y, red.z}.Normalized();
        const Vec3 onItsSide{0.6f, 0.0f, 0.8f};
        const Vec3 onTheFarSide{0.6f, 0.0f, -0.8f};

        for (const bool shadowed : {false, true}) {
            SCOPED_TRACE(shadowed ? "shadowed" : "unshadowed");
            const SurfacePainter painter(backend, shadowed, CullMode::None);
            const SurfacePainter culling(backend, shadowed, CullMode::Back);
            ASSERT_TRUE(painter.pipeline && culling.pipeline);
            ASSERT_TRUE(leaningRed);
            const IntrusivePtr<Mesh> quad = Mesh::Create(*painter.device, QuadData(-0.25f, -0.25f, 0.25f, 0.25f, 0.0f));
            const auto at = [](float x, float y, float normalScale) {
                InstanceData instance{.model = Mat4::Translation(Vec3{x, y, 0.5f}) * Mat4::RotationY(std::numbers::pi_v<float>)};
                instance.params.y = normalScale;
                return instance;
            };

            const PixelBuffer image = CaptureFrame(backend, kBackground, [&] {
                painter.ClearShadowMap();
                painter.Begin();
                painter.LightFrom(onItsSide);
                painter.Draw(*quad, at(-0.5f, 0.5f, 0.0f), *painter.white, *painter.white);
                painter.Draw(*quad, at(0.5f, 0.5f, 1.0f), *painter.white, *leaningRed);
                painter.LightFrom(onTheFarSide);
                painter.Draw(*quad, at(-0.5f, -0.5f, 0.0f), *painter.white, *painter.white);
                painter.device->EndPass();
                culling.Begin();
                culling.LightFrom(onItsSide);
                culling.Draw(*quad, at(0.5f, -0.5f, 0.0f), *painter.white, *painter.white);
                culling.device->EndPass();
            });

            ExpectPixel(image, 16, 12, ShadeOf(turnedRound, onItsSide));
            ExpectPixel(image, 48, 12, ShadeOf(mappedTurnedRound, onItsSide));
            ExpectPixel(image, 16, 36, ShadeOf(turnedRound, onTheFarSide));
            ExpectPixel(image, 48, 36, kBackground);
        }
        backend.WaitIdle();
    }

    /// One shadowed Render() of Renderer3D with a double-sided, a plain and a normal-mapped instance: each is drawn with its textures, the
    /// shadow map stays bound across the changes of pipeline, and a double-sided mesh casts its shadow though its front is turned from the light
    inline void ExpectRendererThreeDToDrawPlainAndSurfaceMaterialsInOneShadowedPass(IRenderer& backend) {
        const Color orange{kOrange.r, kOrange.g, kOrange.b, 255};
        const Color green{kGreen.r, kGreen.g, kGreen.b, 255};
        const IntrusivePtr<ITexture> plainBase = backend.CreateTexture(Array<uint8_t, kPixelChannels>{orange.r, orange.g, orange.b, orange.a}.data(), 1, 1);
        const IntrusivePtr<ITexture> mappedBase = backend.CreateTexture(Array<uint8_t, kPixelChannels>{green.r, green.g, green.b, green.a}.data(), 1, 1);
        const IntrusivePtr<ITexture> leaningGreen = MakeFlatDataTexture(backend, kLeaningGreen);
        ASSERT_TRUE(plainBase && mappedBase && leaningGreen);
        IGpuDevice* device = backend.GetGpuDevice();
        ASSERT_NE(device, nullptr);

        // Two squares that face the camera, and above them a bar turned away from camera and light whose shadow falls on their lower halves
        const IntrusivePtr<Mesh> left = Mesh::Create(*device, QuadData(-2.5f, -1.0f, -0.5f, 1.0f, 0.0f));
        const IntrusivePtr<Mesh> right = Mesh::Create(*device, QuadData(0.5f, -1.0f, 2.5f, 1.0f, 0.0f));
        const IntrusivePtr<Mesh> bar = Mesh::Create(*device, QuadData(-3.0f, -0.5f, 3.0f, 0.5f, 0.0f));
        Scene3D scene;
        scene.light.direction = Vec3{0.0f, -1.0f, -1.0f};
        scene.light.intensity = kSurfaceLight;
        // The squares are at a slant to the light and lit: the bias has to cover what the filter reaches, two texels of this map
        scene.light.shadow = DirectionalShadow{.radius = 5.0f, .resolution = 256, .bias = 0.1f};
        scene.ambient.intensity = kSurfaceAmbient;
        scene.instances.push_back(MeshInstance{bar.Get(), Material{.doubleSided = true}, Mat4::Translation(Vec3{0.0f, 1.5f, 2.0f}) * Mat4::RotationY(std::numbers::pi_v<float>)});
        scene.instances.push_back(MeshInstance{left.Get(), Material{.texture = plainBase}, Mat4::Identity()});
        scene.instances.push_back(MeshInstance{right.Get(), Material{.texture = mappedBase, .normalMap = leaningGreen}, Mat4::Identity()});

        Renderer3D renderer3D;
        const PixelBuffer image = CaptureFrame(backend, kBackground, [&] {
            PassDesc pass;
            pass.colorLoadOp = PassLoadOp::Load;
            const std::expected<void, String> drawn = renderer3D.Render(backend, scene, pass);
            EXPECT_TRUE(drawn.has_value()) << drawn.error().c_str();
        });

        const Vec3 toLight = -scene.light.direction.Normalized();
        const Vec3 flat{0.0f, 0.0f, 1.0f};
        const Vec3 leaning = DecodeNormalTexel(kLeaningGreen).Normalized();
        const float plain = kSurfaceAmbient + kSurfaceLight * LambertTerm(flat, toLight);
        const float mapped = kSurfaceAmbient + kSurfaceLight * LambertTerm(leaning, toLight);
        // Under the shadow the sun gives the specular nothing, too; the viewer of a pixel is the real camera's
        const auto specularAt = [&](uint32_t x, uint32_t y, const Vec3& normal, float sun) {
            return GpuLook::Specular(kSurfaceAmbient, sun, normal, GpuLook::ToViewerAtPixel(scene.camera, kWidth, kHeight, x, y, flat, 0.0f), toLight);
        };
        ExpectPixel(image, 19, 19, Lit(orange, kUntinted, plain, specularAt(19, 19, flat, kSurfaceLight)));
        ExpectPixel(image, 19, 28, Lit(orange, kUntinted, kSurfaceAmbient, specularAt(19, 28, flat, 0.0f)));
        ExpectPixel(image, 44, 19, Lit(green, kUntinted, mapped, specularAt(44, 19, leaning, kSurfaceLight)));
        ExpectPixel(image, 44, 28, Lit(green, kUntinted, kSurfaceAmbient, specularAt(44, 28, leaning, 0.0f)));
        backend.WaitIdle();
        renderer3D.Reset();
    }

}  // namespace BECore::Tests::GpuPass
