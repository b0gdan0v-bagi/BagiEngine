#include <BECore/Renderer/Render3D/Mesh.h>
#include <BECore/Renderer/Render3D/Renderer3D.h>
#include <CoreVulkan/VulkanRendererBackend.h>
#include <Vulkan/VulkanTestSupport.h>
#include <cmath>

namespace BECore::Tests {

    namespace {

        constexpr uint32_t kWidth = 128;
        constexpr uint32_t kHeight = 96;
        constexpr float kAspect = static_cast<float>(kWidth) / static_cast<float>(kHeight);
        constexpr size_t kFaceCorners = 4;
        constexpr uint32_t kTextureSize = 8;
        constexpr size_t kQuadrants = 4;

        const Color kBackground{40, 90, 200, 255};
        const Color kRect{250, 240, 20, 255};
        const Color kWhiteTint{255, 255, 255, 255};
        // The four quarters of the texture, from the top left row by row
        constexpr Array<Color, kQuadrants> kTexels{Color{230, 80, 60, 255}, Color{70, 220, 90, 255}, Color{90, 110, 240, 255}, Color{210, 210, 210, 255}};
        // Inside each of them, away from the edges where the sampler blends two
        constexpr Array<Vec2, kQuadrants> kQuadrantUvs{Vec2{0.25f, 0.25f}, Vec2{0.75f, 0.25f}, Vec2{0.25f, 0.75f}, Vec2{0.75f, 0.75f}};

        float LinearToSrgb(float linear) {
            const float clamped = std::clamp(linear, 0.0f, 1.0f);
            return clamped <= 0.0031308f ? clamped * 12.92f : 1.055f * std::pow(clamped, 1.0f / 2.4f) - 0.055f;
        }

        /// A textured cube seen from the positive side of every axis (+X, +Y and +Z), each of the three faces under another light
        struct CubeScene {
            explicit CubeScene(VulkanRendererBackend& backend) : data(MakeUnitCube()) {
                scene.camera.position = Vec3{1.6f, 1.4f, 2.2f};
                scene.light.direction = Vec3{-1.0f, -2.0f, -3.0f};
                scene.ambient.intensity = 0.15f;

                Vector<uint8_t> pixels;
                for (uint32_t row = 0; row < kTextureSize; ++row) {
                    for (uint32_t column = 0; column < kTextureSize; ++column) {
                        const Color& color = kTexels[(row / (kTextureSize / 2)) * 2 + column / (kTextureSize / 2)];
                        for (const uint8_t channel : {color.r, color.g, color.b, color.a}) {
                            pixels.push_back(channel);
                        }
                    }
                }
                texture = backend.CreateTexture(pixels.data(), kTextureSize, kTextureSize);
                if (IGpuDevice* device = backend.GetGpuDevice()) {
                    cube = Mesh::Create(*device, data, "cube"_intern);
                }
                EXPECT_TRUE(texture && cube);
                scene.instances.push_back(MeshInstance{cube.Get(), Material{texture, kWhiteTint}, Mat4::Identity()});
            }

            /// The scene drawn by Renderer3D, over what the frame holds
            void Render(VulkanRendererBackend& backend) {
                PassDesc pass;
                pass.colorLoadOp = PassLoadOp::Load;
                const std::expected<void, String> drawn = renderer3D.Render(backend, scene, pass);
                EXPECT_TRUE(drawn.has_value()) << drawn.error().c_str();
            }

            MeshData data;
            Scene3D scene;
            IntrusivePtr<ITexture> texture;
            IntrusivePtr<Mesh> cube;
            Renderer3D renderer3D;
        };

        /// The point of the face with the normal @p normal that shows the texture at @p uv, in the cube's space
        Vec3 FacePoint(const MeshData& cube, const Vec3& normal, const Vec2& uv) {
            for (size_t first = 0; first < cube.vertices.size(); first += kFaceCorners) {
                if (!(cube.vertices[first].normal == normal)) {
                    continue;
                }
                Vec3 topLeft;
                Vec3 topRight;
                Vec3 bottomLeft;
                for (size_t corner = first; corner < first + kFaceCorners; ++corner) {
                    const Vertex3D& vertex = cube.vertices[corner];
                    if (vertex.uv.x == 0.0f && vertex.uv.y == 0.0f) {
                        topLeft = vertex.position;
                    } else if (vertex.uv.x == 1.0f && vertex.uv.y == 0.0f) {
                        topRight = vertex.position;
                    } else if (vertex.uv.x == 0.0f) {
                        bottomLeft = vertex.position;
                    }
                }
                return topLeft + (topRight - topLeft) * uv.x + (bottomLeft - topLeft) * uv.y;
            }
            ADD_FAILURE() << "the cube has no such face";
            return {};
        }

        struct Pixel {
            uint32_t x = 0;
            uint32_t y = 0;
        };

        /// Where the world point @p point lands on the back buffer
        Pixel Project(const Camera3D& camera, const Vec3& point) {
            const Vec4 clip = Renderer3D::ViewProjection(camera, kAspect) * Vec4(point, 1.0f);
            const float x = (clip.x / clip.w * 0.5f + 0.5f) * static_cast<float>(kWidth);
            const float y = (0.5f - clip.y / clip.w * 0.5f) * static_cast<float>(kHeight);
            return {static_cast<uint32_t>(x), static_cast<uint32_t>(y)};
        }

        /// What the lit shader should give a texel on a surface with the normal @p normal, worked out in linear light and encoded to sRGB
        Color Lit(const Scene3D& scene, const Vec3& normal, const Color& texel, const Color& tint) {
            const float lambert = LambertTerm(normal, -scene.light.direction.Normalized());
            const Vec4 surface = ColorToLinear(texel);
            const Vec4 tinted = ColorToLinear(tint);
            const Vec4 light = ColorToLinear(scene.light.color);
            const Vec4 ambient = ColorToLinear(scene.ambient.color);
            const auto channel = [&](float surfaceValue, float tintValue, float lightValue, float ambientValue) {
                const float linear = surfaceValue * tintValue * (ambientValue * scene.ambient.intensity + lightValue * scene.light.intensity * lambert);
                return static_cast<uint8_t>(std::lround(LinearToSrgb(linear) * 255.0f));
            };
            return {channel(surface.x, tinted.x, light.x, ambient.x), channel(surface.y, tinted.y, light.y, ambient.y), channel(surface.z, tinted.z, light.z, ambient.z), 255};
        }

        const Array<Vec3, 3> kShownFaces{Vec3{1.0f, 0.0f, 0.0f}, Vec3{0.0f, 1.0f, 0.0f}, Vec3{0.0f, 0.0f, 1.0f}};

        /// The four quarters of the texture on each of the three faces the camera sees, the cube drawn with @p tint and placed by the first
        /// instance, whose model matrix must not scale unevenly
        void ExpectLitCube(const PixelBuffer& image, const CubeScene& cube, const Color& tint) {
            const Mat4& model = cube.scene.instances[0].model;
            for (const Vec3& normal : kShownFaces) {
                for (size_t quadrant = 0; quadrant < kQuadrants; ++quadrant) {
                    SCOPED_TRACE(::testing::Message() << "face " << normal.x << " " << normal.y << " " << normal.z << ", quadrant " << quadrant);
                    const Pixel at = Project(cube.scene.camera, model.TransformPoint(FacePoint(cube.data, normal, kQuadrantUvs[quadrant])));
                    ExpectPixel(image, at.x, at.y, Lit(cube.scene, model.TransformDirection(normal).Normalized(), kTexels[quadrant], tint));
                }
            }
        }

        /// The corners of the picture, which the cube does not reach
        void ExpectCorners(const PixelBuffer& image, const Color& color) {
            ExpectPixel(image, 2, 2, color);
            ExpectPixel(image, kWidth - 3, 2, color);
            ExpectPixel(image, 2, kHeight - 3, color);
            ExpectPixel(image, kWidth - 3, kHeight - 3, color);
        }

    }  // namespace

    TEST(VulkanGpuCubePixelTest, ALitTexturedCubeShowsTheLambertTermOnEveryFaceTheCameraSees) {
        ForEachOffscreenBackend(kWidth, kHeight, [](VulkanRendererBackend& backend) {
            CubeScene cube(backend);
            backend.TakeRenderCounters();
            // No 2D draw: the 3D pass is all the frame holds, and the background is the colour the frame starts with
            const PixelBuffer image = CaptureFrame(backend, kBackground, [&] { cube.Render(backend); });
            ExpectLitCube(image, cube, kWhiteTint);
            ExpectCorners(image, kBackground);

            const RenderCounters counters = backend.TakeRenderCounters();
            EXPECT_EQ(counters.primitives, 1u);
            EXPECT_EQ(counters.drawCalls, 1u);
            EXPECT_EQ(counters.triangles, 12u);
            EXPECT_EQ(counters.textureSwitches, 1u);
        });
    }

    TEST(VulkanGpuCubePixelTest, ATurnedCubeIsLitByItsTurnedNormalsInTheColoursOfTheLights) {
        ForEachOffscreenBackend(kWidth, kHeight, [](VulkanRendererBackend& backend) {
            CubeScene cube(backend);
            // Small enough to leave the same three faces in sight
            cube.scene.instances[0].model = Mat4::RotationY(-0.3f);
            // No two channels alike, in either light or between them, so that a channel taken from the wrong place shows
            cube.scene.light.color = Color{255, 190, 110, 255};
            cube.scene.ambient.color = Color{90, 160, 250, 255};
            cube.scene.ambient.intensity = 0.25f;
            const PixelBuffer image = CaptureFrame(backend, kBackground, [&] { cube.Render(backend); });
            ExpectLitCube(image, cube, kWhiteTint);
            ExpectCorners(image, kBackground);
        });
    }

    TEST(VulkanGpuCubePixelTest, APassThatClearsTakesItsOwnColour) {
        ForEachOffscreenBackend(kWidth, kHeight, [](VulkanRendererBackend& backend) {
            CubeScene cube(backend);
            const Color own{10, 140, 70, 255};
            const PixelBuffer image = CaptureFrame(backend, kBackground, [&] {
                PassDesc pass;
                pass.clearColor = own;
                EXPECT_TRUE(cube.renderer3D.Render(backend, cube.scene, pass).has_value());
            });
            ExpectLitCube(image, cube, kWhiteTint);
            ExpectCorners(image, own);
        });
    }

    TEST(VulkanGpuCubePixelTest, AFartherCubeDrawnAfterANearerOneStaysBehindIt) {
        ForEachOffscreenBackend(kWidth, kHeight, [](VulkanRendererBackend& backend) {
            CubeScene cube(backend);
            // A flat wall behind the cube, drawn last: its +Z face covers the middle of the picture, the cube included
            const Vec3 wallCentre{0.0f, 0.0f, -2.0f};
            const Mat4 wall = Mat4::Translation(wallCentre) * Mat4::Scale(Vec3{5.0f, 4.0f, 0.2f});
            const Color wallTint{255, 80, 80, 255};
            cube.scene.instances.push_back(MeshInstance{cube.cube.Get(), Material{{}, wallTint}, wall});
            const PixelBuffer image = CaptureFrame(backend, kBackground, [&] { cube.Render(backend); });
            ExpectLitCube(image, cube, kWhiteTint);
            // Beside the cube, on the wall: white texture, its tint under the light of its face
            const Pixel beside = Project(cube.scene.camera, Vec3{-1.4f, 0.3f, wallCentre.z + 0.1f});
            ExpectPixel(image, beside.x, beside.y, Lit(cube.scene, Vec3{0.0f, 0.0f, 1.0f}, kWhiteTint, wallTint));
        });
    }

    TEST(VulkanGpuCubePixelTest, A2DRectDrawnAfterThePassCoversTheCube) {
        ForEachOffscreenBackend(kWidth, kHeight, [](VulkanRendererBackend& backend) {
            CubeScene cube(backend);
            const Vec3 front{0.0f, 0.0f, 1.0f};
            const Pixel covered = Project(cube.scene.camera, FacePoint(cube.data, front, kQuadrantUvs[0]));
            const Pixel open = Project(cube.scene.camera, FacePoint(cube.data, front, kQuadrantUvs[3]));
            const PixelBuffer image = CaptureFrame(backend, kBackground, [&] {
                cube.Render(backend);
                backend.DrawFilledRect(static_cast<float>(covered.x) - 2.0f, static_cast<float>(covered.y) - 2.0f, 5.0f, 5.0f, kRect);
                backend.DrawFilledRect(4.0f, 4.0f, 8.0f, 8.0f, kRect);
            });
            ExpectPixel(image, covered.x, covered.y, kRect);
            ExpectPixel(image, open.x, open.y, Lit(cube.scene, front, kTexels[3], kWhiteTint));
            ExpectPixel(image, 8, 8, kRect);
            ExpectPixel(image, kWidth - 3, kHeight - 3, kBackground);
        });
    }

    TEST(VulkanGpuCubePixelTest, EveryOneOfMoreFramesThanAreInFlightShowsItsOwnConstants) {
        ForEachOffscreenBackend(kWidth, kHeight, [](VulkanRendererBackend& backend) {
            CubeScene cube(backend);
            constexpr int kFrames = VulkanRendererBackend::kMaxFramesInFlight * 2 + 1;
            // Frames nobody reads back follow each other with no wait for the last submit, only for the one that frees the slot
            for (int frame = 0; frame < kFrames; ++frame) {
                backend.BeginFrame(kBackground);
                cube.Render(backend);
                backend.Present();
            }
            for (int frame = 0; frame < kFrames; ++frame) {
                SCOPED_TRACE(::testing::Message() << "frame " << frame);
                const Color tint{static_cast<uint8_t>(255 - 40 * frame), static_cast<uint8_t>(60 + 30 * frame), 200, 255};
                cube.scene.instances[0].material.tint = tint;
                // The light is in the Frame block, the tint in the Draw block
                cube.scene.light.intensity = 1.0f - 0.1f * static_cast<float>(frame);
                const PixelBuffer image = CaptureFrame(backend, kBackground, [&] { cube.Render(backend); });
                ExpectLitCube(image, cube, tint);
                ExpectCorners(image, kBackground);
            }
        });
    }

    TEST(VulkanGpuCubePixelTest, AnEmptySceneLeavesThePlain2DPicture) {
        ForEachOffscreenBackend(kWidth, kHeight, [](VulkanRendererBackend& backend) {
            Renderer3D renderer3D;
            const Scene3D empty;
            backend.TakeRenderCounters();
            const PixelBuffer image = CaptureFrame(backend, kBackground, [&] {
                backend.DrawFilledRect(4.0f, 4.0f, 8.0f, 8.0f, kRect);
                PassDesc pass;
                pass.clearColor = Color{10, 140, 70, 255};
                EXPECT_TRUE(renderer3D.Render(backend, empty, pass).has_value());
                backend.DrawFilledRect(40.0f, 40.0f, 8.0f, 8.0f, kRect);
            });
            ExpectPixel(image, 8, 8, kRect);
            ExpectPixel(image, 44, 44, kRect);
            ExpectCorners(image, kBackground);
            EXPECT_EQ(backend.TakeRenderCounters().primitives, 2u);
        });
    }

}  // namespace BECore::Tests
