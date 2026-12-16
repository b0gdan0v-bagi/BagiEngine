#include <BECore/Math/Mat4.h>
#include <BECore/Renderer/HdrImage.h>
#include <BECore/Renderer/Render3D/Environment3D.h>
#include <BECore/Renderer/Render3D/Mesh.h>
#include <BECore/Renderer/Render3D/MeshData.h>
#include <BECore/Renderer/Render3D/Renderer3D.h>
#include <BECore/Renderer/Render3D/Scene3D.h>
#include <Common/LogRecorder.h>
#include <Common/RecordingGpuDevice.h>
#include <Common/RecordingRenderer.h>
#include <cmath>
#include <gtest/gtest.h>
#include <limits>

namespace BECore::Tests {

    namespace {

        constexpr uint32_t kOutputWidth = 320;
        constexpr uint32_t kOutputHeight = 200;
        constexpr uint32_t kEnvironmentWidth = 4;
        constexpr uint32_t kEnvironmentHeight = 2;
        constexpr uint32_t kEnvironmentLevels = 2;
        constexpr uint32_t kEnvironmentTexels = 4 * 2 + 2 * 1;
        constexpr float kTolerance = 1e-5f;
        constexpr float kQuarterTurn = 1.5707964f;
        // The slots of the environment texture: behind the shadow map, if any, and behind the four maps of a surface shader
        constexpr size_t kPlainSlot = 1;
        constexpr size_t kPlainShadowedSlot = 2;
        constexpr size_t kSurfaceSlot = 5;
        constexpr size_t kSurfaceShadowedSlot = 6;

        struct EnvironmentFixture {
            EnvironmentFixture() : device(New<RecordingGpuDevice>()) {
                renderer.width = static_cast<float>(kOutputWidth);
                renderer.height = static_cast<float>(kOutputHeight);
                renderer.SetGpuDevice(device);
                cube = Mesh::Create(*device, MakeUnitCube(), "cube"_intern);
                scene.instances.push_back(MeshInstance{cube.Get(), Material{}, Mat4::Identity()});
                const Vector<uint16_t> texels(kEnvironmentTexels * kHdrImageComponents, 0);
                texture = renderer.CreateHdrTexture({kEnvironmentWidth, kEnvironmentHeight, kEnvironmentLevels, texels});
            }

            Environment3D MakeEnvironment() const {
                Environment3D environment;
                environment.specular = texture;
                environment.levelCount = kEnvironmentLevels;
                return environment;
            }

            void Render() {
                device->draws.clear();
                const std::expected<void, String> rendered = renderer3D.Render(renderer, scene, PassDesc{});
                EXPECT_TRUE(rendered.has_value()) << (rendered ? "" : rendered.error().c_str());
                EXPECT_TRUE(device->errors.empty());
            }

            /// The Frame block of the last draw, which is the lit pass's
            LitFrameConstants Frame() const {
                return device->draws.back().ConstantsAs<LitFrameConstants>(ConstantsSlot::Frame);
            }

            RecordingRenderer renderer;
            IntrusivePtr<RecordingGpuDevice> device;
            IntrusivePtr<Mesh> cube;
            IntrusivePtr<ITexture> texture;
            Scene3D scene;
            Renderer3D renderer3D;
        };

        void ExpectNear(const Vec4& actual, const Vec4& expected) {
            EXPECT_NEAR(actual.x, expected.x, kTolerance);
            EXPECT_NEAR(actual.y, expected.y, kTolerance);
            EXPECT_NEAR(actual.z, expected.z, kTolerance);
            EXPECT_NEAR(actual.w, expected.w, kTolerance);
        }

    }  // namespace

    TEST(Renderer3DEnvironmentTest, TheFrameBlockCarriesTheEnvironmentAndTheFogBehindTheCamera) {
        EnvironmentFixture f;
        Environment3D environment = f.MakeEnvironment();
        environment.irradiance[0] = Vec3{0.25f, 0.5f, 0.75f};
        environment.irradiance[8] = Vec3{-1.0f, 2.0f, 3.0f};
        environment.intensity = 1.5f;
        environment.yawRadians = kQuarterTurn;
        f.scene.environment = environment;
        f.scene.fog = Fog3D{Color{255, 255, 255, 255}, 0.02f, 0.5f, 3.0f, 4.0f};
        f.scene.camera.position = Vec3{1.0f, 2.0f, 3.0f};
        f.Render();

        const LitFrameConstants frame = f.Frame();
        ExpectNear(frame.cameraPosition, Vec4(1.0f, 2.0f, 3.0f, 1.0f));
        ExpectNear(frame.irradiance[0], Vec4(0.25f, 0.5f, 0.75f, 0.0f));
        ExpectNear(frame.irradiance[8], Vec4(-1.0f, 2.0f, 3.0f, 0.0f));
        ExpectNear(frame.environment, Vec4(1.5f, 1.0f, std::cos(kQuarterTurn), std::sin(kQuarterTurn)));
        ExpectNear(frame.fogColor, Vec4(1.0f, 1.0f, 1.0f, 0.02f));
        ExpectNear(frame.fogParams, Vec4(0.5f, 3.0f, 4.0f, 0.0f));
    }

    TEST(Renderer3DEnvironmentTest, WithoutAnEnvironmentOrFogTheTailIsZero) {
        EnvironmentFixture f;
        f.Render();

        const LitFrameConstants frame = f.Frame();
        for (const Vec4& coefficient : frame.irradiance) {
            EXPECT_EQ(coefficient, Vec4{});
        }
        EXPECT_EQ(frame.environment, Vec4{});
        EXPECT_EQ(frame.fogColor.w, 0.0f);
        EXPECT_EQ(frame.fogParams, Vec4{});
    }

    TEST(Renderer3DEnvironmentTest, AFogThatIsNotAFogIsNoFog) {
        EnvironmentFixture f;
        const float notANumber = std::numeric_limits<float>::quiet_NaN();
        for (const Fog3D& fog : {Fog3D{.density = -1.0f}, Fog3D{.density = notANumber}, Fog3D{.density = 0.1f, .heightFalloff = notANumber}, Fog3D{.density = 0.1f, .startDistance = notANumber}}) {
            f.scene.fog = fog;
            f.Render();
            EXPECT_EQ(f.Frame().fogColor.w, 0.0f);
            EXPECT_EQ(f.Frame().fogParams, Vec4{});
        }
        f.scene.fog = Fog3D{.density = 0.1f, .startDistance = -2.0f};
        f.Render();
        EXPECT_EQ(f.Frame().fogParams.z, 0.0f);
    }

    TEST(Renderer3DEnvironmentTest, EveryInstancedVariantBindsTheEnvironmentInItsLastSlotAndTheWhiteTextureWithoutOne) {
        for (const bool shadowed : {false, true}) {
            for (const bool withEnvironment : {false, true}) {
                SCOPED_TRACE(Format("shadowed {} environment {}", shadowed, withEnvironment).c_str());
                EnvironmentFixture f;
                const Array<uint8_t, 4> pixel = {1, 2, 3, 4};
                const IntrusivePtr<ITexture> normals = f.renderer.CreateDataTexture(pixel.data(), 1, 1);
                const IntrusivePtr<Mesh> surface = Mesh::Create(*f.device, MakeUnitCube());
                f.scene.instances.push_back(MeshInstance{surface.Get(), Material{.normalMap = normals}, Mat4::Identity()});
                if (shadowed) {
                    f.scene.light.shadow = DirectionalShadow{};
                }
                if (withEnvironment) {
                    f.scene.environment = f.MakeEnvironment();
                }
                f.Render();

                const Vector<const RecordedDraw*> lit = [&] {
                    Vector<const RecordedDraw*> draws;
                    for (const RecordedDraw& draw : f.device->draws) {
                        if (draw.pipeline->GetDesc().colorAttachment) {
                            draws.push_back(&draw);
                        }
                    }
                    return draws;
                }();
                ASSERT_EQ(lit.size(), 2u);
                const ITexture* expected = withEnvironment ? f.texture.Get() : lit[0]->textures[0];
                EXPECT_EQ(lit[0]->textures[shadowed ? kPlainShadowedSlot : kPlainSlot], expected);
                EXPECT_EQ(lit[1]->textures[shadowed ? kSurfaceShadowedSlot : kSurfaceSlot], expected);
                EXPECT_NE(lit[1]->textures[shadowed ? kSurfaceShadowedSlot - 1 : kSurfaceSlot - 1], f.texture.Get());
            }
        }
    }

    TEST(Renderer3DEnvironmentTest, AnEnvironmentTheShaderCannotReadIsDroppedWithOneWarning) {
        EnvironmentFixture f;
        LogRecorder log;
        const float notANumber = std::numeric_limits<float>::quiet_NaN();
        Vector<Environment3D> unusable(5, f.MakeEnvironment());
        unusable[0].specular = {};
        unusable[1].levelCount = 0;
        unusable[2].levelCount = kEnvironmentLevels + 1;
        unusable[3].yawRadians = notANumber;
        unusable[4].intensity = -1.0f;
        for (const Environment3D& environment : unusable) {
            f.scene.environment = environment;
            f.Render();
            f.Render();
            EXPECT_EQ(f.Frame().environment, Vec4{});
            const ITexture* white = f.device->draws.back().textures[0];
            EXPECT_EQ(f.device->draws.back().textures[kPlainSlot], white);
            // A usable one in between makes the next failure worth a line again
            f.scene.environment = f.MakeEnvironment();
            f.Render();
            EXPECT_GT(f.Frame().environment.x, 0.0f);
        }
        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Warning, {"Renderer3D", "environment"}), unusable.size());
    }

    TEST(Renderer3DEnvironmentTest, AnIntensityOfZeroIsNoEnvironmentAndNeedsNoWarning) {
        EnvironmentFixture f;
        LogRecorder log;
        f.scene.environment = f.MakeEnvironment();
        f.scene.environment->intensity = 0.0f;
        f.Render();

        EXPECT_EQ(f.Frame().environment, Vec4{});
        EXPECT_EQ(f.device->draws.back().textures[kPlainSlot], f.device->draws.back().textures[0]);
        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Warning, {"Renderer3D", "environment"}), 0u);
    }

}  // namespace BECore::Tests
