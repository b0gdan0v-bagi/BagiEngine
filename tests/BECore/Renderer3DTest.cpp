#include <BECore/Renderer/Render3D/Camera3D.h>
#include <BECore/Renderer/Render3D/Mesh.h>
#include <BECore/Renderer/Render3D/Renderer3D.h>
#include <BECore/Renderer/Render3D/Scene3D.h>
#include <BECore/Renderer/Render3D/ShadowCascades.h>
#include <Common/RecordingGpuDevice.h>
#include <Common/RecordingRenderer.h>
#include <Common/Require.h>
#include <cmath>
#include <gtest/gtest.h>
#include <limits>

namespace BECore::Tests {

    namespace {

        constexpr float kTolerance = 1e-5f;
        constexpr size_t kCubeVertexCount = 24;
        constexpr size_t kCubeIndexCount = 36;
        constexpr size_t kTriangleIndexCount = 3;
        constexpr float kAspect = 4.0f / 3.0f;

        float Length(const Vec3& v) {
            return v.Length();
        }

        /// Inside the clip volume of Vulkan, Metal and D3D: x and y in -w..w, z in 0..w, and in front of the camera (w > 0)
        bool IsInsideClip(const Vec4& clip) {
            return clip.w > 0.0f && std::abs(clip.x) <= clip.w && std::abs(clip.y) <= clip.w && clip.z >= 0.0f && clip.z <= clip.w;
        }

    }  // namespace

    TEST(Renderer3DCubeTest, HasOneQuadPerFace) {
        const MeshData cube = MakeUnitCube();
        EXPECT_EQ(cube.vertices.size(), kCubeVertexCount);
        EXPECT_EQ(cube.indices.size(), kCubeIndexCount);
    }

    TEST(Renderer3DCubeTest, EveryIndexIsInRange) {
        const MeshData cube = MakeUnitCube();
        for (const uint32_t index : cube.indices) {
            EXPECT_LT(index, cube.vertices.size());
        }
    }

    TEST(Renderer3DCubeTest, VerticesAreTheCornersOfTheUnitCube) {
        for (const Vertex3D& vertex : MakeUnitCube().vertices) {
            EXPECT_FLOAT_EQ(std::abs(vertex.position.x), 0.5f);
            EXPECT_FLOAT_EQ(std::abs(vertex.position.y), 0.5f);
            EXPECT_FLOAT_EQ(std::abs(vertex.position.z), 0.5f);
        }
    }

    TEST(Renderer3DCubeTest, NormalsAreUnitAndPointAwayFromTheCenter) {
        for (const Vertex3D& vertex : MakeUnitCube().vertices) {
            EXPECT_NEAR(Length(vertex.normal), 1.0f, kTolerance);
            // The vertex lies on the face its normal names: the center is behind that face
            EXPECT_FLOAT_EQ(Dot(vertex.normal, vertex.position), 0.5f);
        }
    }

    TEST(Renderer3DCubeTest, WindingAgreesWithTheNormals) {
        const MeshData cube = MakeUnitCube();
        for (size_t i = 0; i < cube.indices.size(); i += kTriangleIndexCount) {
            const Vertex3D& a = cube.vertices[cube.indices[i]];
            const Vertex3D& b = cube.vertices[cube.indices[i + 1]];
            const Vertex3D& c = cube.vertices[cube.indices[i + 2]];
            const Vec3 faceNormal = Cross(b.position - a.position, c.position - a.position);
            EXPECT_GT(faceNormal.Length(), 0.0f) << "a degenerate triangle at index " << i;
            // Counter-clockwise from outside: the cross product points the way the normal does, so it is parallel and not opposed
            EXPECT_NEAR(Dot(faceNormal.Normalized(), a.normal), 1.0f, kTolerance) << "triangle at index " << i;
            EXPECT_EQ(a.normal, b.normal);
            EXPECT_EQ(a.normal, c.normal);
        }
    }

    TEST(Renderer3DCubeTest, EachFaceHasOneUvSquare) {
        const MeshData cube = MakeUnitCube();
        for (size_t face = 0; face < kCubeVertexCount; face += 4) {
            float minU = 1.0f;
            float maxU = 0.0f;
            float minV = 1.0f;
            float maxV = 0.0f;
            for (size_t corner = 0; corner < 4; ++corner) {
                const Vec2 uv = cube.vertices[face + corner].uv;
                minU = std::min(minU, uv.x);
                maxU = std::max(maxU, uv.x);
                minV = std::min(minV, uv.y);
                maxV = std::max(maxV, uv.y);
            }
            EXPECT_FLOAT_EQ(minU, 0.0f);
            EXPECT_FLOAT_EQ(maxU, 1.0f);
            EXPECT_FLOAT_EQ(minV, 0.0f);
            EXPECT_FLOAT_EQ(maxV, 1.0f);
        }
    }

    TEST(Renderer3DVertexTest, LayoutMatchesTheStruct) {
        const VertexLayout layout = MakeVertex3DLayout();
        EXPECT_EQ(layout.stride, 32u);
        ASSERT_EQ(layout.attributeCount, 3u);
        EXPECT_EQ(layout.attributes[0].location, kVertex3DPositionLocation);
        EXPECT_EQ(layout.attributes[0].format, VertexFormat::Float3);
        EXPECT_EQ(layout.attributes[0].offset, 0u);
        EXPECT_EQ(layout.attributes[1].location, kVertex3DNormalLocation);
        EXPECT_EQ(layout.attributes[1].format, VertexFormat::Float3);
        EXPECT_EQ(layout.attributes[1].offset, 12u);
        EXPECT_EQ(layout.attributes[2].location, kVertex3DUvLocation);
        EXPECT_EQ(layout.attributes[2].format, VertexFormat::Float2);
        EXPECT_EQ(layout.attributes[2].offset, 24u);
        PipelineDesc desc;
        desc.shader = "Test"_intern;
        desc.vertexLayout = layout;
        EXPECT_TRUE(ValidatePipelineDesc(desc).has_value());
    }

    TEST(Renderer3DMeshTest, UploadMakesBuffersOfTheRightSize) {
        RecordingGpuDevice device;
        const MeshData cube = MakeUnitCube();
        const IntrusivePtr<Mesh> mesh = Mesh::Create(device, cube, "cube"_intern);
        ASSERT_TRUE(mesh);
        EXPECT_EQ(mesh->IndexCount(), kCubeIndexCount);
        EXPECT_EQ(device.buffersCreated, 2u);

        const auto& vertexBuffer = static_cast<const RecordedGpuBuffer&>(mesh->GetVertexBuffer());
        const auto& indexBuffer = static_cast<const RecordedGpuBuffer&>(mesh->GetIndexBuffer());
        EXPECT_EQ(vertexBuffer.GetDesc().usage, BufferUsage::Vertex);
        EXPECT_EQ(indexBuffer.GetDesc().usage, BufferUsage::Index);
        EXPECT_EQ(vertexBuffer.GetBytes().size(), cube.vertices.size() * sizeof(Vertex3D));
        EXPECT_EQ(indexBuffer.GetBytes().size(), cube.indices.size() * 4);
        EXPECT_EQ(std::memcmp(vertexBuffer.GetBytes().data(), cube.vertices.data(), vertexBuffer.GetBytes().size()), 0);
        EXPECT_EQ(std::memcmp(indexBuffer.GetBytes().data(), cube.indices.data(), indexBuffer.GetBytes().size()), 0);
        EXPECT_TRUE(device.errors.empty());
    }

    TEST(Renderer3DMeshTest, NoTrianglesGivesNoMesh) {
        RecordingGpuDevice device;
        EXPECT_FALSE(Mesh::Create(device, MeshData{}));
        EXPECT_EQ(device.buffersCreated, 0u);
    }

    TEST(Renderer3DMeshTest, AMeshKnowsTheBoxOfItsVerticesAndAnInstanceMovesIt) {
        RecordingGpuDevice device;
        const IntrusivePtr<Mesh> cube = Mesh::Create(device, MakeUnitCube());
        ASSERT_TRUE(cube);
        const Aabb rest = Require(cube->GetBounds());
        EXPECT_EQ(rest.min, (Vec3{-0.5f, -0.5f, -0.5f}));
        EXPECT_EQ(rest.max, (Vec3{0.5f, 0.5f, 0.5f}));

        const Mat4 model = Mat4::Translation({10.0f, 0.0f, 0.0f}) * Mat4::Scale({2.0f, 4.0f, -6.0f});
        const Aabb placed = Require(WorldBounds(MeshInstance{cube.Get(), Material{}, model}));
        EXPECT_EQ(placed.min, (Vec3{9.0f, -2.0f, -3.0f}));
        EXPECT_EQ(placed.max, (Vec3{11.0f, 2.0f, 3.0f}));
    }

    TEST(Renderer3DMeshTest, AMeshMadeFromBuffersHasNoBox) {
        RecordingGpuDevice device;
        const IntrusivePtr<Mesh> cube = Mesh::Create(device, MakeUnitCube());
        ASSERT_TRUE(cube);
        const IntrusivePtr<Mesh> bare = New<Mesh>(IntrusivePtr<IGpuBuffer>(&cube->GetVertexBuffer()), IntrusivePtr<IGpuBuffer>(&cube->GetIndexBuffer()), cube->IndexCount());

        EXPECT_FALSE(bare->GetBounds().has_value());
        EXPECT_FALSE(WorldBounds(MeshInstance{bare.Get(), Material{}, Mat4::Identity()}).has_value());
        EXPECT_FALSE(WorldBounds(MeshInstance{}).has_value());
    }

    TEST(Renderer3DCameraTest, ProjectsWhatIsInFrontInsideTheClipVolume) {
        const Camera3D camera;  // at (0, 0, 5) looking at the origin
        const Mat4 viewProjection = camera.ProjectionMatrix(kAspect) * camera.ViewMatrix();
        EXPECT_TRUE(IsInsideClip(viewProjection * Vec4(0.0f, 0.0f, 0.0f, 1.0f)));
        for (const Vertex3D& vertex : MakeUnitCube().vertices) {
            EXPECT_TRUE(IsInsideClip(viewProjection * Vec4(vertex.position, 1.0f)));
        }
    }

    TEST(Renderer3DCameraTest, DoesNotProjectWhatIsBehindInsideTheClipVolume) {
        const Camera3D camera;
        const Mat4 viewProjection = camera.ProjectionMatrix(kAspect) * camera.ViewMatrix();
        EXPECT_FALSE(IsInsideClip(viewProjection * Vec4(0.0f, 0.0f, 10.0f, 1.0f)));
        const Vec4 pastFar = viewProjection * Vec4(0.0f, 0.0f, -(camera.farPlane + 1.0f), 1.0f);
        EXPECT_FALSE(IsInsideClip(pastFar));
    }

    TEST(Renderer3DCameraTest, UpIsUpOnTheScreen) {
        const Camera3D camera;
        const Mat4 viewProjection = camera.ProjectionMatrix(kAspect) * camera.ViewMatrix();
        EXPECT_GT((viewProjection * Vec4(0.0f, 1.0f, 0.0f, 1.0f)).y, 0.0f);
        EXPECT_GT((viewProjection * Vec4(1.0f, 0.0f, 0.0f, 1.0f)).x, 0.0f);
    }

    namespace {

        /// The output size the fixture's renderer reports, and a wider one a case switches to
        constexpr uint32_t kOutputWidth = 800;
        constexpr uint32_t kOutputHeight = 600;
        constexpr uint32_t kWiderWidth = 1024;
        constexpr float kOutputAspect = static_cast<float>(kOutputWidth) / static_cast<float>(kOutputHeight);

        /// A renderer with a recording device, and a scene of one lit cube lit from a known side
        struct Renderer3DFixture {
            Renderer3DFixture() : device(New<RecordingGpuDevice>()) {
                renderer.width = static_cast<float>(kOutputWidth);
                renderer.height = static_cast<float>(kOutputHeight);
                renderer.SetGpuDevice(device);
                cube = Mesh::Create(*device, MakeUnitCube(), "cube"_intern);
                scene.light.direction = Vec3{-1.0f, -2.0f, -2.0f};
                scene.light.intensity = 2.0f;
                scene.ambient.intensity = 0.5f;
                scene.instances.push_back(MeshInstance{cube.Get(), Material{}, Mat4::Identity()});
            }

            RecordingRenderer renderer;
            IntrusivePtr<RecordingGpuDevice> device;
            IntrusivePtr<Mesh> cube;
            Scene3D scene;
            Renderer3D renderer3D;
        };

        Array<float, Mat4::kElementCount> ElementsOf(const Mat4& matrix) {
            Array<float, Mat4::kElementCount> elements{};
            std::copy(matrix.Data(), matrix.Data() + Mat4::kElementCount, elements.begin());
            return elements;
        }

        void ExpectNear(const Mat4& actual, const Mat4& expected) {
            const auto a = ElementsOf(actual);
            const auto e = ElementsOf(expected);
            for (size_t i = 0; i < Mat4::kElementCount; ++i) {
                EXPECT_NEAR(a[i], e[i], kTolerance) << "element " << i;
            }
        }

        void ExpectNear(const Vec4& actual, const Vec4& expected) {
            EXPECT_NEAR(actual.x, expected.x, kTolerance);
            EXPECT_NEAR(actual.y, expected.y, kTolerance);
            EXPECT_NEAR(actual.z, expected.z, kTolerance);
            EXPECT_NEAR(actual.w, expected.w, kTolerance);
        }

    }  // namespace

    TEST(Renderer3DColorTest, SrgbToLinearIsTheStandardCurve) {
        EXPECT_FLOAT_EQ(SrgbToLinear(0), 0.0f);
        EXPECT_FLOAT_EQ(SrgbToLinear(255), 1.0f);
        EXPECT_NEAR(SrgbToLinear(10), 10.0f / 255.0f / 12.92f, kTolerance);  // the linear toe
        EXPECT_NEAR(SrgbToLinear(128), 0.2158605f, kTolerance);              // mid grey is darker than half
        EXPECT_LT(SrgbToLinear(100), SrgbToLinear(101));
    }

    TEST(Renderer3DColorTest, AlphaIsNotConverted) {
        const Vec4 linear = ColorToLinear(Color{255, 128, 0, 51});
        ExpectNear(linear, Vec4(1.0f, 0.2158605f, 0.0f, 0.2f));
    }

    TEST(Renderer3DLightTest, LambertTermIsTheClampedDotProduct) {
        const Vec3 toLight = Vec3{1.0f, 2.0f, 2.0f} / 3.0f;
        EXPECT_NEAR(LambertTerm(Vec3{0, 1, 0}, toLight), 2.0f / 3.0f, kTolerance);
        EXPECT_NEAR(LambertTerm(Vec3{1, 0, 0}, toLight), 1.0f / 3.0f, kTolerance);
        EXPECT_FLOAT_EQ(LambertTerm(Vec3{0, -1, 0}, toLight), 0.0f);
        EXPECT_FLOAT_EQ(LambertTerm(Vec3{-1, 0, 0}, toLight), 0.0f);
    }

    TEST(Renderer3DRenderTest, ALitCubeIsOnePassWithDepth) {
        Renderer3DFixture f;
        PassDesc base;
        base.clearColor = Color{10, 20, 30, 255};
        ASSERT_TRUE(f.renderer3D.Render(f.renderer, f.scene, base).has_value());

        EXPECT_TRUE(f.device->errors.empty());
        EXPECT_FALSE(f.device->IsPassOpen());
        EXPECT_EQ(f.device->CountCommands(GpuCommandKind::BeginPass), 1u);
        EXPECT_EQ(f.device->CountCommands(GpuCommandKind::EndPass), 1u);
        EXPECT_EQ(f.device->pipelinesCreated, 1u);
        EXPECT_EQ(f.device->depthTexturesCreated, 1u);
        ASSERT_EQ(f.device->draws.size(), 1u);
        EXPECT_EQ(f.device->draws[0].indexCount, 36u);
        EXPECT_EQ(f.device->draws[0].indexType, IndexType::Uint32);

        const PassDesc& pass = f.device->CommandsOf(GpuCommandKind::BeginPass)[0]->pass;
        ASSERT_TRUE(pass.depth.has_value());
        EXPECT_EQ(pass.depth->loadOp, PassLoadOp::Clear);
        EXPECT_FLOAT_EQ(pass.depth->clearValue, 1.0f);
        EXPECT_EQ(pass.depth->texture->GetWidth(), kOutputWidth);
        EXPECT_EQ(pass.depth->texture->GetHeight(), kOutputHeight);
        EXPECT_EQ(pass.target, nullptr);
        EXPECT_EQ(pass.clearColor.b, 30);
    }

    TEST(Renderer3DRenderTest, TheCallerPicksTheColorLoadOpOfALaterPass) {
        Renderer3DFixture f;
        PassDesc base;
        base.colorLoadOp = PassLoadOp::Load;
        base.depth = PassDepth{nullptr, PassLoadOp::Load, 0.0f};  // ignored: the renderer owns the depth attachment
        ASSERT_TRUE(f.renderer3D.Render(f.renderer, f.scene, base).has_value());
        const PassDesc& pass = f.device->CommandsOf(GpuCommandKind::BeginPass)[0]->pass;
        EXPECT_EQ(pass.colorLoadOp, PassLoadOp::Load);
        ASSERT_TRUE(pass.depth.has_value());
        EXPECT_NE(pass.depth->texture, nullptr);
        EXPECT_EQ(pass.depth->loadOp, PassLoadOp::Clear);
    }

    TEST(Renderer3DRenderTest, ThePipelineIsTheLitOne) {
        Renderer3DFixture f;
        ASSERT_TRUE(f.renderer3D.Render(f.renderer, f.scene, PassDesc{}).has_value());
        const PipelineDesc& desc = f.device->draws[0].pipeline->GetDesc();
        EXPECT_EQ(desc.shader, "Lit3DInstanced"_intern);
        EXPECT_TRUE(desc.depthTest);
        EXPECT_TRUE(desc.depthWrite);
        EXPECT_EQ(desc.depthCompare, DepthCompare::Less);
        EXPECT_EQ(desc.depthFormat, DepthFormat::Depth32Float);
        EXPECT_EQ(desc.cullMode, CullMode::Back);
        EXPECT_EQ(desc.blend, BlendMode::Alpha);
        EXPECT_EQ(desc.frameConstantsSize, sizeof(LitFrameConstants));
        EXPECT_EQ(desc.drawConstantsSize, 0u);
        EXPECT_EQ(desc.vertexLayout.stride, sizeof(Vertex3D));
        EXPECT_EQ(desc.vertexLayout.attributeCount, 3u);
        EXPECT_EQ(desc.instanceLayout.stride, sizeof(InstanceData));
    }

    TEST(Renderer3DRenderTest, FrameConstantsHoldTheCameraAndTheLight) {
        Renderer3DFixture f;
        f.scene.camera.position = Vec3{2.0f, 3.0f, 6.0f};
        f.scene.camera.target = Vec3{0.0f, 0.5f, 0.0f};
        f.scene.light.color = Color{255, 128, 0, 255};
        f.scene.ambient.color = Color{128, 128, 128, 255};
        ASSERT_TRUE(f.renderer3D.Render(f.renderer, f.scene, PassDesc{}).has_value());

        const FrameConstants frame = f.device->draws[0].ConstantsAs<FrameConstants>(ConstantsSlot::Frame);
        const Camera3D& camera = f.scene.camera;
        // Built here from the pieces, not through Camera3D: the aspect is the one of the fixture's output
        const Mat4 expected =
            Mat4::Perspective(camera.fovYRadians, kOutputAspect, camera.nearPlane, camera.farPlane) * Mat4::LookAt(Vec3{2.0f, 3.0f, 6.0f}, Vec3{0.0f, 0.5f, 0.0f}, Vec3{0.0f, 1.0f, 0.0f});
        ExpectNear(frame.viewProjection, expected);
        // The light travels along (-1, -2, -2), so the direction TO it is the opposite, unit
        ExpectNear(frame.lightDirection, Vec4(1.0f / 3.0f, 2.0f / 3.0f, 2.0f / 3.0f, 0.0f));
        EXPECT_NEAR(frame.lightDirection.XYZ().Length(), 1.0f, kTolerance);
        ExpectNear(frame.lightColor, Vec4(2.0f, 2.0f * 0.2158605f, 0.0f, 1.0f));
        ExpectNear(frame.ambientColor, Vec4(0.5f * 0.2158605f, 0.5f * 0.2158605f, 0.5f * 0.2158605f, 1.0f));
        EXPECT_EQ(f.device->draws[0].constants[0].size(), sizeof(LitFrameConstants));
    }

    TEST(Renderer3DRenderTest, InstancesOfOneMeshAndTextureAreOneDraw) {
        Renderer3DFixture f;
        const Mat4 second = Mat4::Translation(Vec3{2.0f, 0.0f, 0.0f}) * Mat4::RotationY(0.5f);
        f.scene.instances[0].model = Mat4::Translation(Vec3{-2.0f, 0.0f, 0.0f});
        f.scene.instances[0].material.tint = Color{255, 0, 0, 255};
        f.scene.instances.push_back(MeshInstance{f.cube.Get(), Material{{}, Color{0, 255, 0, 255}}, second});
        f.scene.instances.push_back(MeshInstance{f.cube.Get(), Material{{}, Color{0, 0, 255, 51}, Rect{0.5f, 0.0f, 0.5f, 1.0f}}, Mat4::Identity()});
        ASSERT_TRUE(f.renderer3D.Render(f.renderer, f.scene, PassDesc{}).has_value());

        EXPECT_TRUE(f.device->errors.empty());
        ASSERT_EQ(f.device->draws.size(), 1u);
        const RecordedDraw& draw = f.device->draws[0];
        ASSERT_EQ(draw.instanceCount, 3u);
        ExpectNear(draw.InstanceAs<InstanceData>(0).model, Mat4::Translation(Vec3{-2.0f, 0.0f, 0.0f}));
        ExpectNear(draw.InstanceAs<InstanceData>(0).tint, Vec4(1.0f, 0.0f, 0.0f, 1.0f));
        ExpectNear(draw.InstanceAs<InstanceData>(1).model, second);
        ExpectNear(draw.InstanceAs<InstanceData>(1).tint, Vec4(0.0f, 1.0f, 0.0f, 1.0f));
        ExpectNear(draw.InstanceAs<InstanceData>(2).tint, Vec4(0.0f, 0.0f, 1.0f, 0.2f));
        ExpectNear(draw.InstanceAs<InstanceData>(2).uvRect, Vec4(0.5f, 0.0f, 0.5f, 1.0f));
    }

    TEST(Renderer3DRenderTest, BothPassesDrawFromOneInstanceBlockAddedBeforeThem) {
        Renderer3DFixture f;
        f.scene.light.shadow = DirectionalShadow{};
        const Array<uint8_t, 4> pixel = {1, 2, 3, 4};
        IntrusivePtr<ITexture> own = f.renderer.CreateTexture(pixel.data(), 1, 1);
        f.scene.instances.push_back(MeshInstance{f.cube.Get(), Material{own}, Mat4::Translation(Vec3{2.0f, 0.0f, 0.0f})});
        ASSERT_TRUE(f.renderer3D.Render(f.renderer, f.scene, PassDesc{}).has_value());

        EXPECT_TRUE(f.device->errors.empty());
        ASSERT_EQ(f.device->CountCommands(GpuCommandKind::AddFrameInstances), 1u);
        EXPECT_EQ(f.device->commands.front().kind, GpuCommandKind::AddFrameInstances);
        // The textures do not split the shadow pass's draw; they do split the lit pass's
        ASSERT_EQ(f.device->draws.size(), 3u);
        EXPECT_EQ(f.device->draws[0].instanceCount, 2u);
        EXPECT_EQ(f.device->draws[1].instanceCount, 1u);
        EXPECT_EQ(f.device->draws[2].instanceCount, 1u);
        EXPECT_EQ(f.device->draws[1].instances, f.device->draws[0].instances);
        EXPECT_EQ(f.device->draws[2].instances, f.device->draws[0].instances);
        ExpectNear(f.device->draws[2].InstanceAs<InstanceData>(0).model, f.device->draws[0].InstanceAs<InstanceData>(1).model);
    }

    TEST(Renderer3DRenderTest, ADeviceWithoutMemoryForTheInstancesOpensThePassesAndDrawsNothing) {
        class NoInstanceMemory : public RecordingGpuDevice {
        public:
            GpuFrameInstances AddFrameInstances(Span<const std::byte>, uint32_t) override {
                return {};
            }
        };
        Renderer3DFixture f;
        const IntrusivePtr<NoInstanceMemory> device = New<NoInstanceMemory>();
        const IntrusivePtr<Mesh> cube = Mesh::Create(*device, MakeUnitCube());
        f.renderer.SetGpuDevice(device);
        f.scene.instances[0].mesh = cube.Get();
        f.scene.light.shadow = DirectionalShadow{};

        EXPECT_TRUE(f.renderer3D.Render(f.renderer, f.scene, PassDesc{}).has_value());

        EXPECT_TRUE(device->errors.empty());
        EXPECT_TRUE(device->draws.empty());
        EXPECT_EQ(device->CountCommands(GpuCommandKind::BeginPass), 2u);
        EXPECT_EQ(device->CountCommands(GpuCommandKind::EndPass), 2u);
    }

    TEST(Renderer3DRenderTest, AnInstanceWithoutATextureGetsOneSharedWhiteTexture) {
        Renderer3DFixture f;
        const Array<uint8_t, 4> pixel = {1, 2, 3, 4};
        IntrusivePtr<ITexture> own = f.renderer.CreateTexture(pixel.data(), 1, 1);
        f.scene.instances.push_back(MeshInstance{f.cube.Get(), Material{own, Color{255, 255, 255, 255}}, Mat4::Identity()});
        f.scene.instances.push_back(MeshInstance{f.cube.Get(), Material{}, Mat4::Identity()});
        f.renderer.texturesCreated = 0;
        ASSERT_TRUE(f.renderer3D.Render(f.renderer, f.scene, PassDesc{}).has_value());

        ASSERT_EQ(f.device->draws.size(), 2u);
        EXPECT_EQ(f.renderer.texturesCreated, 1u);  // the white one, once
        const ITexture* white = f.device->draws[0].textures[0];
        ASSERT_NE(white, nullptr);
        EXPECT_EQ(static_cast<const RecordedTexture*>(white)->GetPixels(), (Vector<uint8_t>{255, 255, 255, 255}));
        EXPECT_EQ(f.device->draws[1].textures[0], own.Get());
    }

    TEST(Renderer3DRenderTest, AnInstanceWithoutAMeshIsSkipped) {
        Renderer3DFixture f;
        f.scene.instances.push_back(MeshInstance{nullptr, Material{}, Mat4::Identity()});
        ASSERT_TRUE(f.renderer3D.Render(f.renderer, f.scene, PassDesc{}).has_value());
        ASSERT_EQ(f.device->draws.size(), 1u);
        EXPECT_EQ(f.device->draws[0].instanceCount, 1u);
        EXPECT_TRUE(f.device->errors.empty());
    }

    TEST(Renderer3DRenderTest, ASceneWithNothingToDrawAsksNothingOfTheRenderer) {
        Renderer3DFixture f;
        f.renderer.texturesCreated = 0;
        Scene3D empty;
        Scene3D withoutMeshes;
        withoutMeshes.instances.push_back(MeshInstance{nullptr, Material{}, Mat4::Identity()});
        RecordingRenderer bare;  // a 2D game on a renderer without a device is not told anything
        for (const Scene3D* scene : {&empty, &withoutMeshes}) {
            EXPECT_TRUE(f.renderer3D.Render(f.renderer, *scene, PassDesc{}).has_value());
            EXPECT_TRUE(f.renderer3D.Render(bare, *scene, PassDesc{}).has_value());
        }
        EXPECT_TRUE(f.device->commands.empty());
        EXPECT_EQ(f.device->pipelinesCreated, 0u);
        EXPECT_EQ(f.device->depthTexturesCreated, 0u);
        EXPECT_EQ(f.renderer.texturesCreated, 0u);
    }

    TEST(Renderer3DRenderTest, ThePipelineAndTheDepthTextureAreMadeOnce) {
        Renderer3DFixture f;
        ASSERT_TRUE(f.renderer3D.Render(f.renderer, f.scene, PassDesc{}).has_value());
        ASSERT_TRUE(f.renderer3D.Render(f.renderer, f.scene, PassDesc{}).has_value());
        EXPECT_EQ(f.device->pipelinesCreated, 1u);
        EXPECT_EQ(f.device->depthTexturesCreated, 1u);
        EXPECT_EQ(f.device->draws.size(), 2u);
        EXPECT_EQ(f.device->draws[0].pipeline, f.device->draws[1].pipeline);
    }

    TEST(Renderer3DRenderTest, AResizeMakesANewDepthTexture) {
        Renderer3DFixture f;
        ASSERT_TRUE(f.renderer3D.Render(f.renderer, f.scene, PassDesc{}).has_value());
        f.renderer.width = static_cast<float>(kWiderWidth);
        ASSERT_TRUE(f.renderer3D.Render(f.renderer, f.scene, PassDesc{}).has_value());
        EXPECT_EQ(f.device->depthTexturesCreated, 2u);
        EXPECT_EQ(f.device->pipelinesCreated, 1u);
        const PassDesc& pass = f.device->CommandsOf(GpuCommandKind::BeginPass)[1]->pass;
        EXPECT_EQ(pass.depth->texture->GetWidth(), kWiderWidth);
        // The aspect of the frame constants follows the size
        const FrameConstants frame = f.device->draws[1].ConstantsAs<FrameConstants>(ConstantsSlot::Frame);
        ExpectNear(frame.viewProjection, Renderer3D::ViewProjection(f.scene.camera, static_cast<float>(kWiderWidth) / static_cast<float>(kOutputHeight)));
    }

    TEST(Renderer3DRenderTest, AnotherDeviceGetsItsOwnPipeline) {
        Renderer3DFixture f;
        ASSERT_TRUE(f.renderer3D.Render(f.renderer, f.scene, PassDesc{}).has_value());

        RecordingRenderer otherRenderer;
        IntrusivePtr<RecordingGpuDevice> otherDevice = New<RecordingGpuDevice>();
        otherRenderer.SetGpuDevice(otherDevice);
        const IntrusivePtr<Mesh> otherCube = Mesh::Create(*otherDevice, MakeUnitCube());
        Scene3D otherScene;
        otherScene.instances.push_back(MeshInstance{otherCube.Get(), Material{}, Mat4::Identity()});
        ASSERT_TRUE(f.renderer3D.Render(otherRenderer, otherScene, PassDesc{}).has_value());
        EXPECT_EQ(f.device->pipelinesCreated, 1u);
        EXPECT_EQ(otherDevice->pipelinesCreated, 1u);
        EXPECT_EQ(otherDevice->draws.size(), 1u);
        EXPECT_TRUE(otherDevice->errors.empty());
    }

    TEST(Renderer3DRenderTest, ARendererWithoutADeviceGetsTheErrorAndNothingIsRecorded) {
        Renderer3DFixture f;
        RecordingRenderer bare;
        const std::expected<void, String> result = f.renderer3D.Render(bare, f.scene, PassDesc{});
        ASSERT_FALSE(result.has_value());
        EXPECT_NE(result.error().find("recording renderer has no GPU device"), String::npos);
        EXPECT_TRUE(f.device->commands.empty());
        EXPECT_EQ(bare.texturesCreated, 0u);
    }

    TEST(Renderer3DRenderTest, ATargetWithNoSizeIsRefused) {
        Renderer3DFixture f;
        f.renderer.height = 0.0f;
        EXPECT_FALSE(f.renderer3D.Render(f.renderer, f.scene, PassDesc{}).has_value());
        EXPECT_TRUE(f.device->commands.empty());
    }

    TEST(Renderer3DRenderTest, ResetLetsGoOfTheDevice) {
        Renderer3DFixture f;
        ASSERT_TRUE(f.renderer3D.Render(f.renderer, f.scene, PassDesc{}).has_value());
        const int32_t references = f.device->GetRefCount();
        f.renderer3D.Reset();
        EXPECT_LT(f.device->GetRefCount(), references);
        ASSERT_TRUE(f.renderer3D.Render(f.renderer, f.scene, PassDesc{}).has_value());
        EXPECT_EQ(f.device->pipelinesCreated, 2u);
    }

    TEST(Renderer3DShaderMathTest, EveryCubeVertexIsInsideTheClipVolumeAndTheLightHitsThreeFaces) {
        Renderer3DFixture f;
        const FrameConstants frame = Renderer3D::MakeFrameConstants(f.scene, kOutputAspect);
        const Vec3 toLight = frame.lightDirection.XYZ();
        size_t lit = 0;
        size_t dark = 0;
        for (const Vertex3D& vertex : MakeUnitCube().vertices) {
            // What the vertex shader computes: clip = viewProjection * model * position
            EXPECT_TRUE(IsInsideClip(frame.viewProjection * Vec4(vertex.position, 1.0f)));
            const float term = LambertTerm(vertex.normal, toLight);
            // The light comes from +X, +Y, +Z (toLight = (1, 2, 2) / 3): the faces with a positive normal axis are lit, the opposite ones are not
            const bool facesLight = vertex.normal.x + vertex.normal.y + vertex.normal.z > 0.0f;
            if (facesLight) {
                EXPECT_GT(term, 0.0f);
                ++lit;
            } else {
                EXPECT_FLOAT_EQ(term, 0.0f);
                ++dark;
            }
        }
        EXPECT_EQ(lit, 12u);
        EXPECT_EQ(dark, 12u);
    }

    namespace {

        constexpr float kShadowRadius = 4.0f;
        constexpr uint32_t kShadowResolution = 256;
        constexpr uint32_t kOtherResolution = 512;
        constexpr float kShadowBias = 0.2f;

        DirectionalShadow TestShadow() {
            return DirectionalShadow{.center = Vec3{1.0f, 2.0f, 3.0f}, .radius = kShadowRadius, .resolution = kShadowResolution, .bias = kShadowBias};
        }

        Vector<GpuCommandKind> KindsFrom(const RecordingGpuDevice& device, size_t first) {
            Vector<GpuCommandKind> kinds;
            for (size_t i = first; i < device.commands.size(); ++i) {
                kinds.push_back(device.commands[i].kind);
            }
            return kinds;
        }

    }  // namespace

    TEST(Renderer3DShadowTest, TheMapIsDrawnByADepthOnlyPassBeforeTheLitPass) {
        Renderer3DFixture f;
        f.scene.light.shadow = TestShadow();
        const Mat4 second = Mat4::Translation(Vec3{2.0f, 0.0f, 0.0f});
        f.scene.instances.push_back(MeshInstance{nullptr, Material{}, Mat4::Identity()});
        f.scene.instances.push_back(MeshInstance{f.cube.Get(), Material{{}, Color{0, 255, 0, 0}}, second});  // casts whatever its alpha
        PassDesc base;
        base.colorLoadOp = PassLoadOp::Load;
        ASSERT_TRUE(f.renderer3D.Render(f.renderer, f.scene, base).has_value());

        EXPECT_TRUE(f.device->errors.empty()) << f.device->errors.front().c_str();
        const auto passes = f.device->CommandsOf(GpuCommandKind::BeginPass);
        ASSERT_EQ(passes.size(), 2u);
        const PassDesc& shadowPass = passes[0]->pass;
        EXPECT_FALSE(shadowPass.colorAttachment);
        ASSERT_TRUE(shadowPass.depth.has_value());
        EXPECT_EQ(shadowPass.depth->loadOp, PassLoadOp::Clear);
        EXPECT_FLOAT_EQ(shadowPass.depth->clearValue, 1.0f);
        EXPECT_EQ(shadowPass.depth->texture->GetWidth(), kShadowResolution);
        EXPECT_EQ(shadowPass.depth->texture->GetHeight(), kShadowResolution);
        const PassDesc& litPass = passes[1]->pass;
        EXPECT_TRUE(litPass.colorAttachment);
        EXPECT_EQ(litPass.colorLoadOp, PassLoadOp::Load);
        ASSERT_TRUE(litPass.depth.has_value());
        EXPECT_EQ(litPass.depth->texture->GetWidth(), kOutputWidth);

        ASSERT_EQ(f.device->draws.size(), 2u);
        const Mat4 lightViewProjection = Renderer3D::LightViewProjection(f.scene.light, *f.scene.light.shadow);
        const RecordedDraw& caster = f.device->draws[0];
        EXPECT_EQ(caster.pipeline->GetDesc().shader, ShaderIds::shadowDepth3DInstanced);
        EXPECT_EQ(caster.pipeline->GetDesc().cullMode, CullMode::Back);
        EXPECT_TRUE(caster.pipeline->GetDesc().depthWrite);
        ExpectNear(caster.ConstantsAs<ShadowPassConstants>(ConstantsSlot::Frame).lightViewProjection, lightViewProjection);

        const RecordedDraw& receiver = f.device->draws[1];
        EXPECT_EQ(receiver.pipeline->GetDesc().shader, ShaderIds::lit3DShadowedInstanced);
        EXPECT_EQ(receiver.depthTextures[1], shadowPass.depth->texture);
        EXPECT_NE(receiver.textures[0], nullptr);
        EXPECT_EQ(receiver.constants[static_cast<size_t>(ConstantsSlot::Frame)].size(), sizeof(LitFrameConstants));
        for (const RecordedDraw& draw : f.device->draws) {
            ASSERT_EQ(draw.instanceCount, 2u);
            ExpectNear(draw.InstanceAs<InstanceData>(1).model, second);
        }

        const ShadowedFrameConstants frame = receiver.ConstantsAs<ShadowedFrameConstants>(ConstantsSlot::Frame);
        const FrameConstants unshadowed = Renderer3D::MakeFrameConstants(f.scene, kOutputAspect);
        ExpectNear(frame.lit.viewProjection, unshadowed.viewProjection);
        ExpectNear(frame.lit.lightDirection, unshadowed.lightDirection);
        ExpectNear(frame.lit.lightColor, unshadowed.lightColor);
        ExpectNear(frame.lit.ambientColor, unshadowed.ambientColor);
        ExpectNear(frame.lightViewProjection, lightViewProjection);
        // The bias is given in world units, and the depth of the map spans the diameter
        ExpectNear(frame.shadowParams, Vec4(1.0f / static_cast<float>(kShadowResolution), kShadowBias / (2.0f * kShadowRadius), 0.0f, 0.0f));
    }

    TEST(Renderer3DShadowTest, ThePipelinesAndTheMapAreKeptAndShadowsSwitchedWithoutRemakingThem) {
        Renderer3DFixture f;
        const auto render = [&f] { EXPECT_TRUE(f.renderer3D.Render(f.renderer, f.scene, PassDesc{}).has_value()); };
        render();
        const Vector<GpuCommandKind> unshadowed = KindsFrom(*f.device, 0);
        EXPECT_EQ(f.device->pipelinesCreated, 1u);
        EXPECT_EQ(f.device->depthTexturesCreated, 1u);

        f.scene.light.shadow = TestShadow();
        render();
        render();
        EXPECT_EQ(f.device->pipelinesCreated, 3u);
        EXPECT_EQ(f.device->depthTexturesCreated, 2u);

        f.scene.light.shadow.reset();
        const size_t first = f.device->commands.size();
        render();
        EXPECT_EQ(KindsFrom(*f.device, first), unshadowed);
        EXPECT_EQ(Back(f.device->draws).pipeline->GetDesc().shader, ShaderIds::lit3DInstanced);
        EXPECT_EQ(Back(f.device->draws).depthTextures[1], nullptr);
        f.scene.light.shadow = TestShadow();
        render();
        EXPECT_EQ(f.device->pipelinesCreated, 3u);
        EXPECT_EQ(f.device->depthTexturesCreated, 2u);

        f.scene.light.shadow->resolution = kOtherResolution;
        render();
        EXPECT_EQ(f.device->pipelinesCreated, 3u);
        EXPECT_EQ(f.device->depthTexturesCreated, 3u);
        ASSERT_NE(Back(f.device->draws).depthTextures[1], nullptr);
        EXPECT_EQ(Back(f.device->draws).depthTextures[1]->GetWidth(), kOtherResolution);

        f.renderer3D.Reset();
        render();
        EXPECT_EQ(f.device->pipelinesCreated, 5u);
        EXPECT_EQ(f.device->depthTexturesCreated, 5u);
        EXPECT_TRUE(f.device->errors.empty());
    }

    TEST(Renderer3DShadowTest, AnotherDeviceGetsAShadowMapOfItsOwn) {
        Renderer3DFixture f;
        f.scene.light.shadow = TestShadow();
        ASSERT_TRUE(f.renderer3D.Render(f.renderer, f.scene, PassDesc{}).has_value());

        RecordingRenderer otherRenderer;
        IntrusivePtr<RecordingGpuDevice> otherDevice = New<RecordingGpuDevice>();
        otherRenderer.SetGpuDevice(otherDevice);
        const IntrusivePtr<Mesh> otherCube = Mesh::Create(*otherDevice, MakeUnitCube());
        f.scene.instances[0].mesh = otherCube.Get();
        ASSERT_TRUE(f.renderer3D.Render(otherRenderer, f.scene, PassDesc{}).has_value());
        EXPECT_EQ(otherDevice->pipelinesCreated, 2u);
        EXPECT_EQ(otherDevice->depthTexturesCreated, 2u);
        EXPECT_TRUE(otherDevice->errors.empty());
    }

    TEST(Renderer3DShadowTest, AShadowThatCoversNothingIsAnErrorAndNothingIsRecorded) {
        Renderer3DFixture f;
        const auto expectRefused = [&f](const char* what) {
            SCOPED_TRACE(what);
            EXPECT_FALSE(f.renderer3D.Render(f.renderer, f.scene, PassDesc{}).has_value());
            EXPECT_TRUE(f.device->commands.empty());
        };
        f.scene.light.shadow = TestShadow();
        f.scene.light.shadow->radius = 0.0f;
        expectRefused("no radius");
        f.scene.light.shadow->radius = -1.0f;
        expectRefused("a negative radius");
        f.scene.light.shadow = TestShadow();
        f.scene.light.shadow->resolution = 0;
        expectRefused("no resolution");
        f.scene.light.shadow = TestShadow();
        f.scene.light.direction = Vec3{};
        expectRefused("no direction");
    }

    TEST(Renderer3DSurfaceTest, EachMaterialGetsItsPipelineItsTexturesAndTheFrameConstantsInBothPasses) {
        Renderer3DFixture f;
        f.scene.light.shadow = TestShadow();
        const Array<uint8_t, 4> pixel = {1, 2, 3, 4};
        const IntrusivePtr<ITexture> normals = f.renderer.CreateDataTexture(pixel.data(), 1, 1);
        // Each on a mesh of its own, so the draws keep the order of the list
        const IntrusivePtr<Mesh> mapped = Mesh::Create(*f.device, MakeUnitCube());
        const IntrusivePtr<Mesh> twoSided = Mesh::Create(*f.device, MakeUnitCube());
        const IntrusivePtr<Mesh> last = Mesh::Create(*f.device, MakeUnitCube());
        f.scene.instances.push_back(MeshInstance{mapped.Get(), Material{.normalMap = normals}, Mat4::Identity()});
        f.scene.instances.push_back(MeshInstance{twoSided.Get(), Material{.doubleSided = true}, Mat4::Identity()});
        f.scene.instances.push_back(MeshInstance{last.Get(), Material{}, Mat4::Identity()});
        f.renderer.texturesCreated = 0;

        for (const bool shadowed : {true, false}) {
            SCOPED_TRACE(shadowed ? "shadowed" : "unshadowed");
            if (!shadowed) {
                f.scene.light.shadow.reset();
            }
            f.device->draws.clear();
            ASSERT_TRUE(f.renderer3D.Render(f.renderer, f.scene, PassDesc{}).has_value());
            EXPECT_TRUE(f.device->errors.empty()) << f.device->errors.front().c_str();

            const size_t lit = shadowed ? 4 : 0;
            ASSERT_EQ(f.device->draws.size(), lit + 4);
            if (shadowed) {
                const Array<CullMode, 4> culled{CullMode::Back, CullMode::Back, CullMode::None, CullMode::Back};
                for (size_t i = 0; i < culled.size(); ++i) {
                    const RecordedDraw& caster = f.device->draws[i];
                    EXPECT_EQ(caster.pipeline->GetDesc().shader, ShaderIds::shadowDepth3DInstanced) << i;
                    EXPECT_EQ(caster.pipeline->GetDesc().cullMode, culled[i]) << i;
                    EXPECT_EQ(caster.constants[0].size(), sizeof(ShadowPassConstants)) << i;
                }
            }
            const ShaderId plain = shadowed ? ShaderId(ShaderIds::lit3DShadowedInstanced) : ShaderId(ShaderIds::lit3DInstanced);
            const ShaderId surface = shadowed ? ShaderId(ShaderIds::lit3DSurfaceShadowedInstanced) : ShaderId(ShaderIds::lit3DSurfaceInstanced);
            const Array<ShaderId, 4> shaders{plain, surface, surface, plain};
            const Array<CullMode, 4> culled{CullMode::Back, CullMode::Back, CullMode::None, CullMode::Back};
            for (size_t i = 0; i < shaders.size(); ++i) {
                SCOPED_TRACE(i);
                const RecordedDraw& draw = f.device->draws[lit + i];
                EXPECT_EQ(draw.pipeline->GetDesc().shader, shaders[i]);
                EXPECT_EQ(draw.pipeline->GetDesc().cullMode, culled[i]);
                EXPECT_EQ(draw.constants[0].size(), sizeof(LitFrameConstants));
                EXPECT_EQ(draw.depthTextures[1] != nullptr, shadowed);
            }
            const size_t normalSlot = shadowed ? 2 : 1;
            const ITexture* white = f.device->draws[lit].textures[0];
            EXPECT_EQ(f.device->draws[lit + 1].textures[normalSlot], normals.Get());
            EXPECT_EQ(f.device->draws[lit + 2].textures[normalSlot], white);
            // A surface draw binds every slot of its shader, the white texture standing in for a map it has none of
            for (const size_t draw : {lit + 1, lit + 2}) {
                for (size_t slot = normalSlot + 1; slot <= normalSlot + 3; ++slot) {
                    EXPECT_EQ(f.device->draws[draw].textures[slot], white) << draw << " slot " << slot;
                }
            }
        }
        // The white texture once; both sets of pipelines are kept
        EXPECT_EQ(f.renderer.texturesCreated, 1u);
        EXPECT_EQ(f.device->pipelinesCreated, 8u);
        ASSERT_TRUE(f.renderer3D.Render(f.renderer, f.scene, PassDesc{}).has_value());
        EXPECT_EQ(f.device->pipelinesCreated, 8u);

        f.renderer3D.Reset();
        ASSERT_TRUE(f.renderer3D.Render(f.renderer, f.scene, PassDesc{}).has_value());
        EXPECT_EQ(f.device->pipelinesCreated, 11u);
    }

    TEST(Renderer3DSurfaceTest, EachMapOfASurfaceLandsInItsSlotWithOrWithoutTheShadowMap) {
        Renderer3DFixture f;
        const Array<uint8_t, 4> pixel = {1, 2, 3, 4};
        const IntrusivePtr<ITexture> normals = f.renderer.CreateDataTexture(pixel.data(), 1, 1);
        const IntrusivePtr<ITexture> metallicRoughness = f.renderer.CreateDataTexture(pixel.data(), 1, 1);
        const IntrusivePtr<ITexture> occlusion = f.renderer.CreateDataTexture(pixel.data(), 1, 1);
        const IntrusivePtr<ITexture> emissive = f.renderer.CreateTexture(pixel.data(), 1, 1);
        const IntrusivePtr<Mesh> onlyOne = Mesh::Create(*f.device, MakeUnitCube());
        const IntrusivePtr<Mesh> every = Mesh::Create(*f.device, MakeUnitCube());
        f.scene.instances.push_back(MeshInstance{onlyOne.Get(), Material{.emissiveMap = emissive}, Mat4::Identity()});
        f.scene.instances.push_back(
            MeshInstance{every.Get(), Material{.normalMap = normals, .metallicRoughnessMap = metallicRoughness, .occlusionMap = occlusion, .emissiveMap = emissive}, Mat4::Identity()});

        for (const bool shadowed : {true, false}) {
            SCOPED_TRACE(shadowed ? "shadowed" : "unshadowed");
            f.scene.light.shadow.reset();
            if (shadowed) {
                f.scene.light.shadow = TestShadow();
            }
            f.device->draws.clear();
            ASSERT_TRUE(f.renderer3D.Render(f.renderer, f.scene, PassDesc{}).has_value());
            EXPECT_TRUE(f.device->errors.empty());

            // The surface draws are the last two; a shadow pass, when there is one, comes before
            ASSERT_GE(f.device->draws.size(), 2u);
            const RecordedDraw& first = f.device->draws[f.device->draws.size() - 2];
            const RecordedDraw& second = f.device->draws.back();
            const size_t firstMap = shadowed ? 2 : 1;
            const ITexture* white = first.textures[0];
            EXPECT_EQ(first.textures[firstMap], white);
            EXPECT_EQ(first.textures[firstMap + 1], white);
            EXPECT_EQ(first.textures[firstMap + 2], white);
            EXPECT_EQ(first.textures[firstMap + 3], emissive.Get());
            EXPECT_EQ(second.textures[firstMap], normals.Get());
            EXPECT_EQ(second.textures[firstMap + 1], metallicRoughness.Get());
            EXPECT_EQ(second.textures[firstMap + 2], occlusion.Get());
            EXPECT_EQ(second.textures[firstMap + 3], emissive.Get());
            EXPECT_EQ(second.depthTextures[1] != nullptr, shadowed);
        }
    }

    TEST(Renderer3DSurfaceTest, ARefusedSurfacePipelineRecordsNothing) {
        class NoSurfaces : public RecordingGpuDevice {
        public:
            std::expected<IntrusivePtr<IGpuPipeline>, String> CreatePipeline(const PipelineDesc& desc) override {
                if (desc.shader == ShaderIds::lit3DSurfaceShadowedInstanced) {
                    return std::unexpected(String("no such shader"));
                }
                return RecordingGpuDevice::CreatePipeline(desc);
            }
        };
        Renderer3DFixture f;
        const IntrusivePtr<NoSurfaces> device = New<NoSurfaces>();
        const IntrusivePtr<Mesh> cube = Mesh::Create(*device, MakeUnitCube());
        f.renderer.SetGpuDevice(device);
        f.scene.instances[0].mesh = cube.Get();
        f.scene.instances.push_back(MeshInstance{cube.Get(), Material{.alphaCutoff = 0.5f}, Mat4::Identity()});
        f.scene.instances.push_back(MeshInstance{cube.Get(), Material{}, Mat4::Translation(Vec3{100.0f, 0.0f, 0.0f})});
        f.scene.light.shadow = TestShadow();

        EXPECT_FALSE(f.renderer3D.Render(f.renderer, f.scene, PassDesc{}).has_value());
        EXPECT_TRUE(device->commands.empty());
        EXPECT_EQ(f.renderer.TakeRenderCounters().culledInstances, 0u) << "a refusal records nothing";
    }

    namespace {

        // Against the fixture's camera, which looks from (0, 0, 5) at the origin: the picture is about 7.7 wide there
        constexpr Vec3 kFarAside{100.0f, 0.0f, 0.0f};
        constexpr Vec3 kOnTheRightEdge{4.2f, 0.0f, 0.0f};
        constexpr Vec3 kBehindTheCamera{0.0f, 0.0f, 10.0f};

        MeshInstance At(const IntrusivePtr<Mesh>& mesh, const Vec3& place, Color tint = Color{255, 255, 255, 255}) {
            return MeshInstance{mesh.Get(), Material{{}, tint}, Mat4::Translation(place)};
        }

        /// Where the instances of @p draw are
        Vector<float> PlacesX(const RecordedDraw& draw) {
            Vector<float> places;
            for (uint32_t i = 0; i < draw.instanceCount; ++i) {
                places.push_back((draw.InstanceAs<InstanceData>(i).model * Vec4{0.0f, 0.0f, 0.0f, 1.0f}).x);
            }
            return places;
        }

    }  // namespace

    TEST(Renderer3DCullingTest, OnlyWhatReachesTheViewIsDrawnAndTheRestIsCounted) {
        Renderer3DFixture f;
        f.scene.instances.push_back(At(f.cube, kFarAside));
        f.scene.instances.push_back(At(f.cube, kOnTheRightEdge));
        f.scene.instances.push_back(MeshInstance{nullptr, Material{}, Mat4::Translation(kFarAside)});
        ASSERT_TRUE(f.renderer3D.Render(f.renderer, f.scene, PassDesc{}).has_value());

        ASSERT_EQ(f.device->draws.size(), 1u);
        EXPECT_EQ(PlacesX(f.device->draws[0]), (Vector<float>{0.0f, kOnTheRightEdge.x}));
        const RenderCounters counted = f.renderer.TakeRenderCounters();
        EXPECT_EQ(counted.culledInstances, 1u);
        EXPECT_EQ(counted.culledShadowInstances, 0u) << "nothing casts a shadow";
    }

    TEST(Renderer3DCullingTest, AnInstancesOwnBoxIsUsedInsteadOfItsMeshs) {
        Renderer3DFixture f;
        // The cube itself is in view at the origin; the box this instance names around it lies far aside, and the next one far aside reaches back
        MeshInstance boxedAway = At(f.cube, Vec3{});
        boxedAway.bounds = Aabb{kFarAside, kFarAside + Vec3{1.0f, 1.0f, 1.0f}};
        MeshInstance boxedHere = At(f.cube, kFarAside);
        boxedHere.bounds = Aabb{-kFarAside, Vec3{1.0f, 1.0f, 1.0f}};
        f.scene.instances = {boxedAway, boxedHere};
        ASSERT_TRUE(f.renderer3D.Render(f.renderer, f.scene, PassDesc{}).has_value());

        ASSERT_EQ(f.device->draws.size(), 1u);
        EXPECT_EQ(PlacesX(f.device->draws[0]), Vector<float>{kFarAside.x});
        EXPECT_EQ(f.renderer.TakeRenderCounters().culledInstances, 1u);
    }

    TEST(Renderer3DCullingTest, AnInstanceWithoutAMeshIsNeverCountedWhateverBoxItNames) {
        Renderer3DFixture f;
        MeshInstance meshless{nullptr, Material{}, Mat4::Translation(kFarAside)};
        meshless.bounds = Aabb{Vec3{-1.0f, -1.0f, -1.0f}, Vec3{1.0f, 1.0f, 1.0f}};
        f.scene.instances = {At(f.cube, Vec3{}), meshless};
        ASSERT_TRUE(f.renderer3D.Render(f.renderer, f.scene, PassDesc{}).has_value());

        ASSERT_EQ(f.device->draws.size(), 1u);
        EXPECT_EQ(PlacesX(f.device->draws[0]), Vector<float>{0.0f});
        const RenderCounters counted = f.renderer.TakeRenderCounters();
        EXPECT_EQ(counted.culledInstances, 0u);
        EXPECT_EQ(counted.culledShadowInstances, 0u);
    }

    TEST(Renderer3DCullingTest, EachPassDrawsWhatItLooksThrough) {
        Renderer3DFixture f;
        // The light's box is behind the camera: the cube at the origin is in the picture alone, the one there in the shadow map alone
        f.scene.light.shadow = DirectionalShadow{.center = kBehindTheCamera, .radius = 2.0f};
        f.scene.instances.push_back(At(f.cube, kBehindTheCamera + Vec3{0.5f, 0.0f, 0.0f}));
        f.scene.instances.push_back(At(f.cube, kFarAside));
        ASSERT_TRUE(f.renderer3D.Render(f.renderer, f.scene, PassDesc{}).has_value());

        EXPECT_TRUE(f.device->errors.empty()) << f.device->errors.front().c_str();
        EXPECT_EQ(f.device->CountCommands(GpuCommandKind::AddFrameInstances), 1u);
        ASSERT_EQ(f.device->draws.size(), 2u);
        EXPECT_EQ(PlacesX(f.device->draws[0]), Vector<float>{0.5f});
        EXPECT_EQ(PlacesX(f.device->draws[1]), Vector<float>{0.0f});
        const RenderCounters counted = f.renderer.TakeRenderCounters();
        EXPECT_EQ(counted.culledInstances, 2u);
        EXPECT_EQ(counted.culledShadowInstances, 2u);
    }

    TEST(Renderer3DCullingTest, AShadowBoxThatHoldsTheViewStillTakesWhatIsOutOfViewAndLeavesWhatItMisses) {
        Renderer3DFixture f;
        f.scene.camera.farPlane = 10.0f;
        f.scene.light.shadow = DirectionalShadow{.radius = 50.0f};
        constexpr float kAsideInTheBox = 30.0f;
        f.scene.instances = {At(f.cube, Vec3{}), At(f.cube, Vec3{1.0f, 0.0f, 0.0f}), At(f.cube, Vec3{kAsideInTheBox, 0.0f, 0.0f}), At(f.cube, Vec3{1000.0f, 0.0f, 0.0f})};
        ASSERT_TRUE(f.renderer3D.Render(f.renderer, f.scene, PassDesc{}).has_value());

        ASSERT_EQ(f.device->draws.size(), 2u);
        EXPECT_EQ(PlacesX(f.device->draws[0]), (Vector<float>{0.0f, 1.0f, kAsideInTheBox}));
        EXPECT_EQ(PlacesX(f.device->draws[1]), (Vector<float>{0.0f, 1.0f}));
        RenderCounters counted = f.renderer.TakeRenderCounters();
        EXPECT_EQ(counted.culledInstances, 2u);
        EXPECT_EQ(counted.culledShadowInstances, 1u);

        // All of them in the picture: the map has them all, though no box was tested against the light
        f.scene.instances.resize(2);
        f.device->draws.clear();
        ASSERT_TRUE(f.renderer3D.Render(f.renderer, f.scene, PassDesc{}).has_value());
        ASSERT_EQ(f.device->draws.size(), 2u);
        EXPECT_EQ(f.device->draws[0].instanceCount, 2u);
        EXPECT_EQ(f.device->draws[1].instanceCount, 2u);
        counted = f.renderer.TakeRenderCounters();
        EXPECT_EQ(counted.culledShadowInstances, 0u);
    }

    TEST(Renderer3DCullingTest, AListInViewIsDrawnWholeInBothPassesWhateverTheShadowBoxHolds) {
        Renderer3DFixture f;
        f.scene.camera.farPlane = 10.0f;
        f.scene.instances = {At(f.cube, Vec3{}), At(f.cube, Vec3{1.0f, 0.0f, 0.0f}), MeshInstance{nullptr, Material{}, Mat4::Translation(kFarAside)}};

        // No light; a box that holds the view; a box that holds the instances and not the view; a box that holds neither
        struct Case {
            Optional<DirectionalShadow> shadow;
            uint32_t culledInShadowMap;
        };
        const Array<Case, 4> cases{{
            {std::nullopt, 0},
            {DirectionalShadow{.radius = 50.0f}, 0},
            {DirectionalShadow{.radius = 3.0f}, 0},
            {DirectionalShadow{.center = kBehindTheCamera, .radius = 2.0f}, 2},
        }};
        for (size_t i = 0; i < cases.size(); ++i) {
            f.scene.light.shadow = cases[i].shadow;
            f.device->draws.clear();
            ASSERT_TRUE(f.renderer3D.Render(f.renderer, f.scene, PassDesc{}).has_value()) << i;

            ASSERT_FALSE(f.device->draws.empty()) << i;
            EXPECT_EQ(PlacesX(f.device->draws.back()), (Vector<float>{0.0f, 1.0f})) << i << ": the picture";
            if (cases[i].culledInShadowMap == 0 && cases[i].shadow) {
                ASSERT_EQ(f.device->draws.size(), 2u) << i;
                EXPECT_EQ(PlacesX(f.device->draws[0]), (Vector<float>{0.0f, 1.0f})) << i << ": the shadow map";
            }
            const RenderCounters counted = f.renderer.TakeRenderCounters();
            EXPECT_EQ(counted.culledInstances, 0u) << i;
            EXPECT_EQ(counted.culledShadowInstances, cases[i].culledInShadowMap) << i;
        }
    }

    TEST(Renderer3DCullingTest, OneInstanceOutOfViewIsCulledAmongManyInViewWhereverItIs) {
        Renderer3DFixture f;
        // More instances than the renderer tests together, and the places around the borders of its blocks of 8 and groups of 64
        constexpr size_t kCount = 150;
        for (const size_t outOfView : {size_t{0}, size_t{7}, size_t{8}, size_t{63}, size_t{64}, size_t{127}, size_t{128}, kCount - 1}) {
            f.scene.instances.clear();
            Vector<float> inView;
            for (size_t i = 0; i < kCount; ++i) {
                const float shift = 0.02f * static_cast<float>(i);
                f.scene.instances.push_back(At(f.cube, i == outOfView ? kFarAside : Vec3{shift, 0.0f, 0.0f}));
                if (i != outOfView) {
                    inView.push_back(shift);
                }
            }
            f.device->draws.clear();
            ASSERT_TRUE(f.renderer3D.Render(f.renderer, f.scene, PassDesc{}).has_value()) << outOfView;

            ASSERT_EQ(f.device->draws.size(), 1u) << outOfView;
            const Vector<float> drawn = PlacesX(f.device->draws[0]);
            ASSERT_EQ(drawn.size(), inView.size()) << outOfView;
            for (size_t i = 0; i < drawn.size(); ++i) {
                EXPECT_FLOAT_EQ(drawn[i], inView[i]) << outOfView;
            }
            EXPECT_EQ(f.renderer.TakeRenderCounters().culledInstances, 1u) << outOfView;
        }
    }

    TEST(Renderer3DCullingTest, EachGroupOfAListKeepsWhatItsOwnPassesReach) {
        Renderer3DFixture f;
        // A box behind the camera: nothing is in both passes. The first group of 64 is all in the picture, the second all in the box, the rest by turns
        f.scene.light.shadow = DirectionalShadow{.center = kBehindTheCamera, .radius = 2.0f};
        constexpr size_t kCount = 150;
        constexpr size_t kInPictureTo = 64;
        constexpr size_t kInBoxTo = 128;
        f.scene.instances.clear();
        Vector<float> inPicture;
        Vector<float> inShadowMap;
        for (size_t i = 0; i < kCount; ++i) {
            const float shift = 0.02f * static_cast<float>(i);
            const bool picture = i < kInPictureTo || (i >= kInBoxTo && i % 2 == 0);
            const Vec3 place = picture ? Vec3{shift, 0.0f, 0.0f} : kBehindTheCamera + Vec3{-shift * 0.5f, 0.0f, 0.0f};
            f.scene.instances.push_back(At(f.cube, place));
            (picture ? inPicture : inShadowMap).push_back(place.x);
        }
        ASSERT_TRUE(f.renderer3D.Render(f.renderer, f.scene, PassDesc{}).has_value());

        ASSERT_EQ(f.device->draws.size(), 2u);
        EXPECT_EQ(PlacesX(f.device->draws[0]), inShadowMap);
        EXPECT_EQ(PlacesX(f.device->draws[1]), inPicture);
        const RenderCounters counted = f.renderer.TakeRenderCounters();
        EXPECT_EQ(counted.culledInstances, kCount - inPicture.size());
        EXPECT_EQ(counted.culledShadowInstances, kCount - inShadowMap.size());

        // Then the same list all in view, under a box that holds it all
        f.scene.light.shadow = DirectionalShadow{.radius = 4.0f};
        for (size_t i = 0; i < kCount; ++i) {
            f.scene.instances[i] = At(f.cube, Vec3{0.02f * static_cast<float>(i), 0.0f, 0.0f});
        }
        f.device->draws.clear();
        ASSERT_TRUE(f.renderer3D.Render(f.renderer, f.scene, PassDesc{}).has_value());
        ASSERT_EQ(f.device->draws.size(), 2u);
        EXPECT_EQ(f.device->draws[0].instanceCount, kCount);
        EXPECT_EQ(f.device->draws[1].instanceCount, kCount);
        const RenderCounters again = f.renderer.TakeRenderCounters();
        EXPECT_EQ(again.culledInstances, 0u);
        EXPECT_EQ(again.culledShadowInstances, 0u);
    }

    TEST(Renderer3DCullingTest, AnInstanceWithoutAPlaceIsDrawnWhetherTheRestIsInViewOrNot) {
        Renderer3DFixture f;
        constexpr float kNan = std::numeric_limits<float>::quiet_NaN();
        const MeshInstance nowhere = At(f.cube, Vec3{kNan, 0.0f, 0.0f});
        const IntrusivePtr<Mesh> boxless = New<Mesh>(IntrusivePtr<IGpuBuffer>(&f.cube->GetVertexBuffer()), IntrusivePtr<IGpuBuffer>(&f.cube->GetIndexBuffer()), f.cube->IndexCount());
        const MeshInstance unboxed = At(boxless, kFarAside);
        for (const bool somethingOutOfView : {false, true}) {
            f.scene.instances = {At(f.cube, Vec3{}), nowhere, unboxed, At(f.cube, Vec3{1.0f, 0.0f, 0.0f})};
            if (somethingOutOfView) {
                f.scene.instances.push_back(At(f.cube, kFarAside));
            }
            f.device->draws.clear();
            ASSERT_TRUE(f.renderer3D.Render(f.renderer, f.scene, PassDesc{}).has_value()) << somethingOutOfView;

            // The boxless mesh is its own draw, so the cubes keep theirs
            ASSERT_EQ(f.device->draws.size(), 2u) << somethingOutOfView;
            uint32_t drawn = 0;
            for (const RecordedDraw& draw : f.device->draws) {
                drawn += draw.instanceCount;
            }
            EXPECT_EQ(drawn, 4u) << somethingOutOfView;
            EXPECT_EQ(f.renderer.TakeRenderCounters().culledInstances, somethingOutOfView ? 1u : 0u) << somethingOutOfView;
        }
    }

    TEST(Renderer3DCullingTest, TranslucentInstancesKeepListOrderAroundACulledOne) {
        Renderer3DFixture f;
        const IntrusivePtr<Mesh> other = Mesh::Create(*f.device, MakeUnitCube());
        const Color translucent{255, 255, 255, 128};
        f.scene.instances = {At(f.cube, Vec3{1.0f, 0.0f, 0.0f}, translucent), At(other, kFarAside, translucent), At(f.cube, Vec3{-1.0f, 0.0f, 0.0f}, translucent), At(other, Vec3{}, translucent)};
        ASSERT_TRUE(f.renderer3D.Render(f.renderer, f.scene, PassDesc{}).has_value());

        ASSERT_EQ(f.device->draws.size(), 2u);
        EXPECT_EQ(PlacesX(f.device->draws[0]), (Vector<float>{1.0f, -1.0f}));
        EXPECT_EQ(PlacesX(f.device->draws[1]), Vector<float>{0.0f});
    }

    TEST(Renderer3DCullingTest, WithEverythingCulledBothPassesStillOpenAndNoBlockIsAdded) {
        Renderer3DFixture f;
        f.scene.light.shadow = DirectionalShadow{.radius = 2.0f};
        f.scene.instances[0].model = Mat4::Translation(kFarAside);
        PassDesc base;
        base.clearColor = Color{10, 20, 30, 255};
        ASSERT_TRUE(f.renderer3D.Render(f.renderer, f.scene, base).has_value());

        EXPECT_TRUE(f.device->errors.empty()) << f.device->errors.front().c_str();
        EXPECT_EQ(f.device->CountCommands(GpuCommandKind::AddFrameInstances), 0u);
        EXPECT_TRUE(f.device->draws.empty());
        const auto passes = f.device->CommandsOf(GpuCommandKind::BeginPass);
        ASSERT_EQ(passes.size(), 2u);
        EXPECT_EQ(passes[1]->pass.colorLoadOp, PassLoadOp::Clear);
        EXPECT_EQ(f.device->CountCommands(GpuCommandKind::EndPass), 2u);
    }

    TEST(Renderer3DCullingTest, ALongListIsCulledInstanceByInstanceAndAShorterOneAfterItKeepsNothing) {
        Renderer3DFixture f;
        // The light's box is behind the camera, so no place is in both passes
        f.scene.light.shadow = DirectionalShadow{.center = kBehindTheCamera, .radius = 2.0f};
        const IntrusivePtr<Mesh> boxless = New<Mesh>(IntrusivePtr<IGpuBuffer>(&f.cube->GetVertexBuffer()), IntrusivePtr<IGpuBuffer>(&f.cube->GetIndexBuffer()), f.cube->IndexCount());
        constexpr size_t kCount = 19;
        constexpr size_t kBoxless = 11;  // one of those nowhere
        constexpr size_t kShorter = 3;
        Vector<float> inPicture;
        Vector<float> inShadowMap;
        f.scene.instances.clear();
        for (size_t i = 0; i < kCount; ++i) {
            // By turns in view, in the light's box and nowhere, each at an x of its own
            const float shift = 0.05f * static_cast<float>(i);
            const Array<Vec3, 3> places{Vec3{shift, 0.0f, 0.0f}, kBehindTheCamera + Vec3{-shift, 0.0f, 0.0f}, kFarAside + Vec3{shift, 0.0f, 0.0f}};
            const Vec3 place = places[i % places.size()];
            f.scene.instances.push_back(At(f.cube, place));
            if (i % places.size() == 0) {
                inPicture.push_back(place.x);
            } else if (i % places.size() == 1) {
                inShadowMap.push_back(place.x);
            }
        }
        ASSERT_TRUE(f.renderer3D.Render(f.renderer, f.scene, PassDesc{}).has_value());
        ASSERT_EQ(f.device->draws.size(), 2u);
        EXPECT_EQ(PlacesX(f.device->draws[0]), inShadowMap);
        EXPECT_EQ(PlacesX(f.device->draws[1]), inPicture);
        RenderCounters counted = f.renderer.TakeRenderCounters();
        EXPECT_EQ(counted.culledInstances, kCount - inPicture.size());
        EXPECT_EQ(counted.culledShadowInstances, kCount - inShadowMap.size());

        // One without a box, far from both volumes: drawn in both passes and counted in neither
        f.scene.instances[kBoxless] = At(boxless, kFarAside);
        f.device->draws.clear();
        ASSERT_TRUE(f.renderer3D.Render(f.renderer, f.scene, PassDesc{}).has_value());
        ASSERT_EQ(f.device->draws.size(), 4u);
        EXPECT_EQ(PlacesX(f.device->draws[1]), Vector<float>{kFarAside.x});
        EXPECT_EQ(PlacesX(f.device->draws[3]), Vector<float>{kFarAside.x});
        counted = f.renderer.TakeRenderCounters();
        EXPECT_EQ(counted.culledInstances, kCount - inPicture.size() - 1);
        EXPECT_EQ(counted.culledShadowInstances, kCount - inShadowMap.size() - 1);

        f.scene.instances.resize(kShorter);
        f.device->draws.clear();
        ASSERT_TRUE(f.renderer3D.Render(f.renderer, f.scene, PassDesc{}).has_value());
        ASSERT_EQ(f.device->draws.size(), 2u);
        EXPECT_EQ(f.device->draws[0].instanceCount, 1u);
        EXPECT_EQ(f.device->draws[1].instanceCount, 1u);
        counted = f.renderer.TakeRenderCounters();
        EXPECT_EQ(counted.culledInstances, kShorter - 1);
        EXPECT_EQ(counted.culledShadowInstances, kShorter - 1);
    }

    TEST(Renderer3DCullingTest, SwitchedOffEveryInstanceIsDrawnAndNoneCounted) {
        Renderer3DFixture f;
        f.scene.light.shadow = DirectionalShadow{.radius = 2.0f};
        f.scene.instances.push_back(At(f.cube, kFarAside));
        f.renderer3D.SetCullingEnabled(false);
        ASSERT_TRUE(f.renderer3D.Render(f.renderer, f.scene, PassDesc{}).has_value());

        ASSERT_EQ(f.device->draws.size(), 2u);
        for (const RecordedDraw& draw : f.device->draws) {
            EXPECT_EQ(draw.instanceCount, 2u);
        }
        const RenderCounters counted = f.renderer.TakeRenderCounters();
        EXPECT_EQ(counted.culledInstances, 0u);
        EXPECT_EQ(counted.culledShadowInstances, 0u);
    }

    namespace {

        constexpr float kCascadeDistance = 20.0f;

        DirectionalShadow CascadedShadow(uint32_t cascades) {
            return DirectionalShadow{.resolution = kShadowResolution, .cascades = cascades, .distance = kCascadeDistance};
        }

        /// The cascades the renderer of @p f is to fit to its scene
        ShadowCascades FitOf(const Renderer3DFixture& f) {
            Vector<Optional<Aabb>> casters;
            for (const MeshInstance& instance : f.scene.instances) {
                casters.push_back(WorldBounds(instance));
            }
            return FitShadowCascades(f.scene.camera, kOutputAspect, f.scene.light.direction, *f.scene.light.shadow, {casters.data(), casters.size()});
        }

        void ExpectRect(const Rect& actual, float x, float y, float side) {
            EXPECT_EQ(actual.x, x);
            EXPECT_EQ(actual.y, y);
            EXPECT_EQ(actual.w, side);
            EXPECT_EQ(actual.h, side);
        }

    }  // namespace

    TEST(Renderer3DShadowTest, CascadesAreOnePassIntoAnAtlasWithATileAndAMatrixEach) {
        Renderer3DFixture f;
        f.scene.light.shadow = CascadedShadow(3);
        ASSERT_TRUE(f.renderer3D.Render(f.renderer, f.scene, PassDesc{}).has_value());

        EXPECT_TRUE(f.device->errors.empty()) << f.device->errors.front().c_str();
        const auto passes = f.device->CommandsOf(GpuCommandKind::BeginPass);
        ASSERT_EQ(passes.size(), 2u);
        const PassDesc& shadowPass = passes[0]->pass;
        ASSERT_TRUE(shadowPass.depth.has_value());
        EXPECT_EQ(shadowPass.depth->loadOp, PassLoadOp::Clear);
        EXPECT_EQ(shadowPass.depth->texture->GetWidth(), 2 * kShadowResolution);
        EXPECT_EQ(shadowPass.depth->texture->GetHeight(), 2 * kShadowResolution);

        const ShadowCascades fit = FitOf(f);
        ASSERT_EQ(f.device->draws.size(), 4u);
        const float side = static_cast<float>(kShadowResolution);
        const Array<Vec2, 3> tiles{Vec2{0.0f, 0.0f}, Vec2{side, 0.0f}, Vec2{0.0f, side}};
        for (size_t i = 0; i < tiles.size(); ++i) {
            SCOPED_TRACE(i);
            const RecordedDraw& caster = f.device->draws[i];
            ExpectRect(caster.viewport, tiles[i].x, tiles[i].y, side);
            ExpectRect(caster.scissor, tiles[i].x, tiles[i].y, side);
            ExpectNear(caster.ConstantsAs<ShadowPassConstants>(ConstantsSlot::Frame).lightViewProjection, fit.viewProjections[i]);
        }

        const RecordedDraw& receiver = f.device->draws[3];
        EXPECT_EQ(receiver.pipeline->GetDesc().shader, ShaderIds::lit3DShadowedInstanced);
        EXPECT_EQ(receiver.depthTextures[1], shadowPass.depth->texture);
        const LitFrameConstants frame = receiver.ConstantsAs<LitFrameConstants>(ConstantsSlot::Frame);
        ExpectNear(frame.shadowed.lightViewProjection, fit.base);
        ExpectNear(frame.shadowed.shadowParams, Vec4(1.0f / side, 0.0f, 3.0f, 0.0f));
        for (size_t i = 0; i < tiles.size(); ++i) {
            ExpectNear(frame.cascades[i], fit.sampling[i]);
        }
    }

    TEST(Renderer3DShadowTest, ACasterOutOfViewTowardTheLightIsInTheCascadesAndWhatMissesThemIsCounted) {
        Renderer3DFixture f;
        f.scene.light.shadow = CascadedShadow(2);
        // High toward the light over what the camera sees, and behind the camera: its shadow is in the picture, it is not
        const Vec3 tall = -f.scene.light.direction.Normalized() * 30.0f;
        f.scene.instances.push_back(At(f.cube, tall));
        f.scene.instances.push_back(At(f.cube, Vec3{1000.0f, 0.0f, 0.0f}));
        ASSERT_TRUE(f.renderer3D.Render(f.renderer, f.scene, PassDesc{}).has_value());

        ASSERT_EQ(f.device->draws.size(), 3u);
        EXPECT_EQ(f.device->draws[0].instanceCount, 2u);
        EXPECT_EQ(f.device->draws[1].instanceCount, 2u);
        EXPECT_EQ(f.device->draws[2].instanceCount, 1u);
        const Mat4 culled = f.device->draws[2].ConstantsAs<ShadowedFrameConstants>(ConstantsSlot::Frame).lightViewProjection;
        const float depth = culled.TransformPoint(tall).z;
        EXPECT_GT(depth, 0.0f);
        EXPECT_LT(depth, 1.0f);
        const RenderCounters counted = f.renderer.TakeRenderCounters();
        EXPECT_EQ(counted.culledInstances, 2u);
        EXPECT_EQ(counted.culledShadowInstances, 1u);

        // The fit takes the boxes whether or not the passes are culled by them
        f.renderer3D.SetCullingEnabled(false);
        f.device->draws.clear();
        ASSERT_TRUE(f.renderer3D.Render(f.renderer, f.scene, PassDesc{}).has_value());
        ASSERT_EQ(f.device->draws.size(), 3u);
        ExpectNear(f.device->draws[2].ConstantsAs<ShadowedFrameConstants>(ConstantsSlot::Frame).lightViewProjection, culled);
    }

    TEST(Renderer3DShadowTest, SwitchingCascadesRemakesTheMapWhenItsSizeChangesAndNoPipeline) {
        Renderer3DFixture f;
        f.scene.light.shadow = TestShadow();
        const auto render = [&f](uint32_t cascades) {
            f.scene.light.shadow->cascades = cascades;
            const size_t first = f.device->commands.size();
            EXPECT_TRUE(f.renderer3D.Render(f.renderer, f.scene, PassDesc{}).has_value());
            EXPECT_TRUE(f.device->errors.empty());
            return KindsFrom(*f.device, first);
        };
        render(0);
        const Vector<GpuCommandKind> fixedBox = render(0);
        const uint32_t pipelines = f.device->pipelinesCreated;
        const uint32_t textures = f.device->depthTexturesCreated;

        render(1);  // one cascade is a map of the size of the fixed box's
        EXPECT_EQ(f.device->depthTexturesCreated, textures);
        render(2);
        EXPECT_EQ(f.device->depthTexturesCreated, textures + 1);
        EXPECT_EQ(Back(f.device->draws).depthTextures[1]->GetWidth(), 2 * kShadowResolution);
        EXPECT_EQ(Back(f.device->draws).depthTextures[1]->GetHeight(), kShadowResolution);
        render(3);
        EXPECT_EQ(f.device->depthTexturesCreated, textures + 2);
        render(4);
        EXPECT_EQ(f.device->depthTexturesCreated, textures + 2);
        EXPECT_EQ(render(0), fixedBox);
        EXPECT_EQ(f.device->depthTexturesCreated, textures + 3);
        EXPECT_EQ(f.device->pipelinesCreated, pipelines);
    }

    TEST(Renderer3DShadowTest, CascadesNeedADistancePastTheNearPlaneAndNoRadius) {
        Renderer3DFixture f;
        f.scene.light.shadow = CascadedShadow(2);
        const auto expectRefused = [&f](const char* what) {
            SCOPED_TRACE(what);
            EXPECT_FALSE(f.renderer3D.Render(f.renderer, f.scene, PassDesc{}).has_value());
            EXPECT_TRUE(f.device->commands.empty());
        };
        f.scene.light.shadow->distance = f.scene.camera.nearPlane;
        expectRefused("a distance at the near plane");
        f.scene.light.shadow->distance = std::numeric_limits<float>::infinity();
        expectRefused("a distance without an end");
        f.scene.light.shadow = CascadedShadow(2);
        f.scene.light.shadow->resolution = 0;
        expectRefused("no resolution");

        f.scene.light.shadow = CascadedShadow(2);
        f.scene.light.shadow->radius = 0.0f;
        EXPECT_TRUE(f.renderer3D.Render(f.renderer, f.scene, PassDesc{}).has_value());
    }

    namespace {

        LocalLight LampAt(const Vec3& position, float range) {
            LocalLight light;
            light.position = position;
            light.range = range;
            return light;
        }

        /// The places along x of the lamps each instance of @p draw takes, by the Frame block of the draw
        Vector<Vector<float>> LampsOf(const RecordedDraw& draw) {
            const LitFrameConstants frame = draw.ConstantsAs<LitFrameConstants>(ConstantsSlot::Frame);
            Vector<Vector<float>> lamps;
            for (uint32_t i = 0; i < draw.instanceCount; ++i) {
                const InstanceData data = draw.InstanceAs<InstanceData>(i);
                Vector<float>& of = lamps.emplace_back();
                for (uint32_t slot = 0; slot < static_cast<uint32_t>(data.params.w); ++slot) {
                    of.push_back(frame.localLights[UnpackLightIndex(data.lights, slot)].positionRange.x);
                }
            }
            return lamps;
        }

    }  // namespace

    TEST(Renderer3DLocalLightTest, TheFrameBlockCarriesTheCameraBehindTheLocalLights) {
        Renderer3DFixture f;
        f.scene.camera.position = Vec3{1.0f, 2.0f, 3.0f};
        f.scene.instances = {At(f.cube, Vec3{0.0f, 0.0f, 0.0f})};
        ASSERT_TRUE(f.renderer3D.Render(f.renderer, f.scene, PassDesc{}).has_value());

        ASSERT_EQ(f.device->draws.size(), 1u);
        const LitFrameConstants frame = f.device->draws[0].ConstantsAs<LitFrameConstants>(ConstantsSlot::Frame);
        EXPECT_EQ(frame.cameraPosition, Vec4(1.0f, 2.0f, 3.0f, 1.0f));
    }

    TEST(Renderer3DLocalLightTest, EachInstanceTakesTheLampsThatReachItWhereverBatchingPutsIt) {
        for (const bool culling : {true, false}) {
            SCOPED_TRACE(culling ? "culled" : "unculled");
            Renderer3DFixture f;
            f.renderer3D.SetCullingEnabled(culling);
            const IntrusivePtr<Mesh> other = Mesh::Create(*f.device, MakeUnitCube());
            // The draws gather the two cubes, so the second instance of the list is drawn last
            f.scene.instances = {At(f.cube, Vec3{-2.0f, 0.0f, 0.0f}), At(other, Vec3{0.0f, 0.0f, 0.0f}), At(f.cube, Vec3{2.0f, 0.0f, 0.0f})};
            f.scene.localLights = {LampAt({-2.5f, 0.0f, 0.0f}, 1.0f), LampAt(kFarAside, 1.0f), LampAt({2.5f, 0.0f, 0.0f}, 1.0f), LampAt({0.5f, 1.0f, 0.0f}, 3.0f)};
            ASSERT_TRUE(f.renderer3D.Render(f.renderer, f.scene, PassDesc{}).has_value());

            EXPECT_TRUE(f.device->errors.empty()) << f.device->errors.front().c_str();
            ASSERT_EQ(f.device->draws.size(), 2u);
            const LitFrameConstants frame = f.device->draws[0].ConstantsAs<LitFrameConstants>(ConstantsSlot::Frame);
            // The lamp out of view has no place
            EXPECT_EQ(frame.localLights[0].positionRange.x, -2.5f);
            EXPECT_EQ(frame.localLights[1].positionRange.x, 2.5f);
            EXPECT_EQ(frame.localLights[2].positionRange.x, 0.5f);
            EXPECT_EQ(frame.localLights[3].positionRange, Vec4{});
            EXPECT_EQ(LampsOf(f.device->draws[0]), (Vector<Vector<float>>{{-2.5f, 0.5f}, {2.5f, 0.5f}}));
            EXPECT_EQ(LampsOf(f.device->draws[1]), (Vector<Vector<float>>{{0.5f}}));

            const RenderCounters counted = f.renderer.TakeRenderCounters();
            EXPECT_EQ(counted.localLights, 3u);
            EXPECT_EQ(counted.droppedLights, 0u);
            EXPECT_EQ(counted.lightLimitedInstances, 0u);
        }
    }

    TEST(Renderer3DLocalLightTest, TheCountersSayWhatTheTwoLimitsLeftOut) {
        Renderer3DFixture f;
        f.scene.instances.push_back(At(f.cube, kFarAside));
        for (uint32_t i = 0; i < kMaxLocalLights + 3; ++i) {
            f.scene.localLights.push_back(LampAt({0.0f, 1.0f, 0.0f}, 4.0f));
        }
        ASSERT_TRUE(f.renderer3D.Render(f.renderer, f.scene, PassDesc{}).has_value());

        const RenderCounters counted = f.renderer.TakeRenderCounters();
        EXPECT_EQ(counted.localLights, kMaxLocalLights);
        EXPECT_EQ(counted.droppedLights, 3u);
        EXPECT_EQ(counted.lightLimitedInstances, 1u) << "the culled cube is not drawn and not counted";
        EXPECT_EQ(f.device->draws[0].InstanceAs<InstanceData>(0).params.w, static_cast<float>(kMaxLightsPerObject));

        // Without a lamp the next picture is as it was before there were any
        f.scene.localLights.clear();
        f.device->draws.clear();
        ASSERT_TRUE(f.renderer3D.Render(f.renderer, f.scene, PassDesc{}).has_value());
        EXPECT_EQ(f.device->draws[0].InstanceAs<InstanceData>(0).params.w, 0.0f);
        EXPECT_EQ(f.device->draws[0].ConstantsAs<LitFrameConstants>(ConstantsSlot::Frame).localLights[0].positionRange, Vec4{});
        EXPECT_EQ(f.renderer.TakeRenderCounters().localLights, 0u);
    }

    TEST(Renderer3DShadowTest, TheMatrixOfTheLightPutsTheSphereIntoTheMap) {
        DirectionalLight light;
        light.direction = Vec3{0.0f, 0.0f, -3.0f};  // need not be unit
        const DirectionalShadow shadow = TestShadow();
        const Mat4 matrix = Renderer3D::LightViewProjection(light, shadow);
        const auto at = [&matrix, &shadow](const Vec3& offset) { return matrix * Vec4(shadow.center + offset, 1.0f); };
        ExpectNear(at(Vec3{}), Vec4(0.0f, 0.0f, 0.5f, 1.0f));
        ExpectNear(at(Vec3{kShadowRadius, 0.0f, 0.0f}), Vec4(1.0f, 0.0f, 0.5f, 1.0f));
        ExpectNear(at(Vec3{0.0f, kShadowRadius, 0.0f}), Vec4(0.0f, 1.0f, 0.5f, 1.0f));
        // The lamp is toward +Z: nearer to it is a smaller depth
        ExpectNear(at(Vec3{0.0f, 0.0f, kShadowRadius}), Vec4(0.0f, 0.0f, 0.0f, 1.0f));
        ExpectNear(at(Vec3{0.0f, 0.0f, -kShadowRadius}), Vec4(0.0f, 0.0f, 1.0f, 1.0f));
    }

    TEST(Renderer3DShadowTest, ALightStraightDownOrUpHasAMatrix) {
        const DirectionalShadow shadow = TestShadow();
        for (const float y : {-2.0f, 2.0f}) {
            SCOPED_TRACE(y);
            DirectionalLight light;
            light.direction = Vec3{0.0f, y, 0.0f};
            const Mat4 matrix = Renderer3D::LightViewProjection(light, shadow);
            for (const float element : ElementsOf(matrix)) {
                EXPECT_TRUE(std::isfinite(element));
            }
            ExpectNear(matrix * Vec4(shadow.center, 1.0f), Vec4(0.0f, 0.0f, 0.5f, 1.0f));
            EXPECT_NEAR(std::abs((matrix * Vec4(shadow.center + Vec3{kShadowRadius, 0.0f, 0.0f}, 1.0f)).x), 1.0f, kTolerance);
            const Vec3 towardTheLamp{0.0f, y < 0.0f ? 1.0f : -1.0f, 0.0f};
            EXPECT_NEAR((matrix * Vec4(shadow.center + towardTheLamp * (kShadowRadius * 0.5f), 1.0f)).z, 0.25f, kTolerance);
        }
    }

}  // namespace BECore::Tests
