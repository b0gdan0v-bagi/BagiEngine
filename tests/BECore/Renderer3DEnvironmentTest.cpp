#include <BECore/Math/Mat4.h>
#include <BECore/Renderer/HdrImage.h>
#include <BECore/Renderer/Render3D/Environment3D.h>
#include <BECore/Renderer/Render3D/Mesh.h>
#include <BECore/Renderer/Render3D/MeshData.h>
#include <BECore/Renderer/Render3D/Renderer3D.h>
#include <BECore/Renderer/Render3D/Scene3D.h>
#include <Common/AllocCheck.h>
#include <Common/LogRecorder.h>
#include <Common/RecordingGpuDevice.h>
#include <Common/RecordingRenderer.h>
#include <algorithm>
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
        // A pair of skies of 4 x 2 each, with their two levels
        constexpr uint32_t kPairSkyHeight = 2;
        constexpr uint32_t kPairTexels = 4 * 4 + 2 * 2;
        constexpr float kQuarterTurn = 1.5707964f;
        // The slots of the environment texture: behind the shadow map, if any, and behind the four maps of a surface shader
        constexpr size_t kPlainSlot = 1;
        constexpr size_t kPlainShadowedSlot = 2;
        constexpr size_t kSurfaceSlot = 5;
        constexpr size_t kSurfaceShadowedSlot = 6;
        constexpr TextureSampling kRepeatingInU{.wrap = {.u = TextureWrap::Repeat, .v = TextureWrap::Clamp}};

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

            /// MakeEnvironment() with a second sky at @p weight
            Environment3D MakePair(float weight) {
                const Vector<uint16_t> texels(kPairTexels * kHdrImageComponents, 0);
                Environment3D environment = MakeEnvironment();
                environment.specular = renderer.CreateHdrTexture({kEnvironmentWidth, 2 * kPairSkyHeight, kEnvironmentLevels, texels});
                environment.irradiance[0] = Vec3{1.0f, 2.0f, 4.0f};
                environment.irradiance[1] = Vec3{0.5f, 0.5f, 0.5f};
                environment.blend = EnvironmentBlend3D{};
                environment.blend->irradiance[0] = Vec3{3.0f, 2.0f, 0.0f};
                environment.blend->weight = weight;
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

        bool IsSky(const RecordedDraw& draw) {
            return draw.pipeline->GetDesc().shader == ShaderIds::sky;
        }

        size_t CountSkyDraws(const RecordingGpuDevice& device) {
            return static_cast<size_t>(std::count_if(device.draws.begin(), device.draws.end(), IsSky));
        }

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
        ExpectNear(frame.irradiance[1], Vec4{});
        ExpectNear(frame.irradiance[8], Vec4(-1.0f, 2.0f, 3.0f, 0.0f));
        ExpectNear(frame.environment, Vec4(1.5f, 1.0f, std::cos(kQuarterTurn), std::sin(kQuarterTurn)));
        ExpectNear(frame.fogColor, Vec4(1.0f, 1.0f, 1.0f, 0.02f));
        ExpectNear(frame.fogParams, Vec4(0.5f, 3.0f, 4.0f, 0.0f));
    }

    TEST(Renderer3DEnvironmentTest, ABlendMixesTheIrradianceAndGivesBothShadersTheSkyHeightAndTheClampedWeight) {
        struct Case {
            float given;
            float used;
        };
        for (const Case item : {Case{0.0f, 0.0f}, Case{0.25f, 0.25f}, Case{1.0f, 1.0f}, Case{-2.0f, 0.0f}, Case{3.0f, 1.0f}}) {
            SCOPED_TRACE(::testing::Message() << "weight " << item.given);
            EnvironmentFixture f;
            f.scene.environment = f.MakePair(item.given);
            f.Render();

            const float height = static_cast<float>(kPairSkyHeight);
            const LitFrameConstants frame = f.Frame();
            ExpectNear(frame.irradiance[0], Vec4(1.0f + 2.0f * item.used, 2.0f, 4.0f - 4.0f * item.used, height));
            ExpectNear(frame.irradiance[1], Vec4(Vec3{0.5f, 0.5f, 0.5f} * (1.0f - item.used), item.used));
            EXPECT_EQ(frame.irradiance[2].w, 0.0f);
            EXPECT_EQ(frame.environment.y, static_cast<float>(kEnvironmentLevels - 1));
            const SkyConstants sky = f.device->draws[0].ConstantsAs<SkyConstants>(ConstantsSlot::Frame);
            EXPECT_EQ(sky.right.w, height);
            EXPECT_EQ(sky.up.w, item.used);
        }
    }

    TEST(Renderer3DEnvironmentTest, ABlendWithoutAWeightThatIsANumberOrAPairTextureIsDropped) {
        EnvironmentFixture f;
        LogRecorder log;
        f.scene.environment = f.MakePair(std::numeric_limits<float>::quiet_NaN());
        f.Render();
        EXPECT_EQ(f.Frame().environment, Vec4{});
        EXPECT_EQ(CountSkyDraws(*f.device), 0u);

        f.scene.environment = f.MakeEnvironment();
        f.Render();
        const Vector<uint16_t> texels(kEnvironmentWidth * 3 * kHdrImageComponents, 0);
        f.scene.environment = f.MakePair(0.5f);
        f.scene.environment->specular = f.renderer.CreateHdrTexture({kEnvironmentWidth, 3, 1, texels});
        f.scene.environment->levelCount = 1;
        f.Render();
        EXPECT_EQ(f.Frame().environment, Vec4{});
        EXPECT_EQ(CountSkyDraws(*f.device), 0u);
        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Warning, {"Renderer3D", "environment"}), 2u);
    }

    TEST(Renderer3DEnvironmentTest, AWarmFrameWithAnEnvironmentAndFogAllocatesNothing) {
        EnvironmentFixture f;
        const IntrusivePtr<QuietFrameDevice> quiet = New<QuietFrameDevice>();
        f.renderer.SetGpuDevice(quiet);
        f.scene.environment = f.MakeEnvironment();
        f.scene.fog.density = 0.1f;
        const PassDesc base;
        ASSERT_TRUE(f.renderer3D.Render(f.renderer, f.scene, base).has_value());

        ExpectNoAllocations([&] { EXPECT_TRUE(f.renderer3D.Render(f.renderer, f.scene, base).has_value()); });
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
                        if (draw.pipeline->GetDesc().colorAttachment && !IsSky(draw)) {
                            draws.push_back(&draw);
                        }
                    }
                    return draws;
                }();
                ASSERT_EQ(lit.size(), 2u);
                const ITexture* expected = withEnvironment ? f.texture.Get() : lit[0]->textures[0];
                EXPECT_EQ(lit[0]->textures[shadowed ? kPlainShadowedSlot : kPlainSlot], expected);
                EXPECT_EQ(lit[1]->textures[shadowed ? kSurfaceShadowedSlot : kSurfaceSlot], expected);
                EXPECT_EQ(lit[0]->samplings[shadowed ? kPlainShadowedSlot : kPlainSlot], kRepeatingInU);
                EXPECT_EQ(lit[1]->samplings[shadowed ? kSurfaceShadowedSlot : kSurfaceSlot], kRepeatingInU);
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

    TEST(Renderer3DEnvironmentTest, TheSkyIsTheFirstDrawOfThePassAndReadsTheEnvironmentTextureAtSlotZero) {
        EnvironmentFixture f;
        f.scene.environment = f.MakeEnvironment();
        f.scene.environment->skyIntensity = 2.5f;
        f.scene.environment->yawRadians = kQuarterTurn;
        f.scene.camera.position = Vec3{1.0f, 2.0f, 6.0f};
        f.scene.camera.target = Vec3{0.0f, 1.0f, 0.0f};
        f.Render();

        ASSERT_EQ(f.device->draws.size(), 2u);
        const RecordedDraw& sky = f.device->draws[0];
        ASSERT_TRUE(IsSky(sky));
        EXPECT_FALSE(IsSky(f.device->draws[1]));
        EXPECT_EQ(sky.textures[0], f.texture.Get());
        EXPECT_EQ(sky.samplings[0], kRepeatingInU);
        EXPECT_EQ(sky.constants[static_cast<size_t>(ConstantsSlot::Frame)].size(), sizeof(SkyConstants));
        const SkyConstants constants = sky.ConstantsAs<SkyConstants>(ConstantsSlot::Frame);
        const SkyConstants expected = Renderer3D::MakeSkyConstants(f.scene, static_cast<float>(kOutputWidth) / kOutputHeight);
        ExpectNear(constants.right, expected.right);
        ExpectNear(constants.up, expected.up);
        ExpectNear(constants.forward, expected.forward);
        ExpectNear(constants.sky, Vec4(2.5f, std::cos(kQuarterTurn), std::sin(kQuarterTurn), 0.0f));
        EXPECT_EQ(constants.right.w, 0.0f) << "a single sky";
        EXPECT_EQ(constants.up.w, 0.0f);
        // The lit draw after it has its own pipeline and block
        EXPECT_EQ(f.device->draws[1].constants[static_cast<size_t>(ConstantsSlot::Frame)].size(), sizeof(LitFrameConstants));
    }

    TEST(Renderer3DEnvironmentTest, TheSkyBlockHoldsTheCameraBasisScaledToTheViewForTheAspectOfTheTarget) {
        Scene3D scene;
        scene.camera.position = Vec3{0.0f, 0.0f, 5.0f};
        scene.camera.target = Vec3{0.0f, 0.0f, 0.0f};
        scene.camera.fovYRadians = kQuarterTurn;
        const SkyConstants constants = Renderer3D::MakeSkyConstants(scene, 2.0f);

        // Looking along -Z with Y up: right +X, a half height of tan(45 degrees) = 1 and a half width of 2
        ExpectNear(constants.forward, Vec4(0.0f, 0.0f, -1.0f, 0.0f));
        ExpectNear(constants.right, Vec4(2.0f, 0.0f, 0.0f, 0.0f));
        ExpectNear(constants.up, Vec4(0.0f, 1.0f, 0.0f, 0.0f));
        ExpectNear(constants.sky, Vec4(0.0f, 0.0f, 0.0f, 0.0f));
    }

    TEST(Renderer3DEnvironmentTest, TheSkyPassesTheChecksOfTheLightingAndNeedsNothingMore) {
        const float notANumber = std::numeric_limits<float>::quiet_NaN();
        struct Case {
            const char* name;
            void (*change)(Environment3D&, float);
            bool drawn;
        };
        const Array<Case, 11> cases{Case{"as it is", [](Environment3D&, float) {}, true},
                                    Case{"showSky off", [](Environment3D& e, float) { e.showSky = false; }, false},
                                    Case{"sky intensity 0", [](Environment3D& e, float) { e.skyIntensity = 0.0f; }, false},
                                    Case{"sky intensity below 0", [](Environment3D& e, float) { e.skyIntensity = -1.0f; }, false},
                                    Case{"sky intensity NaN", [](Environment3D& e, float nan) { e.skyIntensity = nan; }, false},
                                    Case{"sky intensity infinite", [](Environment3D& e, float) { e.skyIntensity = std::numeric_limits<float>::infinity(); }, false},
                                    Case{"no texture", [](Environment3D& e, float) { e.specular = {}; }, false},
                                    Case{"level count 0", [](Environment3D& e, float) { e.levelCount = 0; }, false},
                                    Case{"too many levels", [](Environment3D& e, float) { e.levelCount = kEnvironmentLevels + 1; }, false},
                                    Case{"yaw NaN", [](Environment3D& e, float nan) { e.yawRadians = nan; }, false},
                                    Case{"lighting intensity 0", [](Environment3D& e, float) { e.intensity = 0.0f; }, true}};
        for (const Case& item : cases) {
            SCOPED_TRACE(item.name);
            EnvironmentFixture f;
            f.scene.environment = f.MakeEnvironment();
            item.change(*f.scene.environment, notANumber);
            f.Render();
            EXPECT_EQ(CountSkyDraws(*f.device), item.drawn ? 1u : 0u);
        }
        EnvironmentFixture none;
        none.Render();
        EXPECT_EQ(CountSkyDraws(*none.device), 0u);
    }

    TEST(Renderer3DEnvironmentTest, AnEnvironmentOfNoLightStillShowsTheSkyAndLightsTheInstanceWithTheFlatAmbient) {
        EnvironmentFixture f;
        LogRecorder log;
        f.scene.environment = f.MakeEnvironment();
        f.scene.environment->intensity = 0.0f;
        f.Render();

        ASSERT_EQ(CountSkyDraws(*f.device), 1u);
        EXPECT_EQ(f.Frame().environment.x, 0.0f);
        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Warning, {"Renderer3D"}), 0u);
    }

    TEST(Renderer3DEnvironmentTest, TheSkyIsTheFirstColourDrawAlsoBehindAShadowMapAndBindsNoShadowTexture) {
        EnvironmentFixture f;
        f.scene.environment = f.MakeEnvironment();
        f.scene.light.shadow = DirectionalShadow{};
        f.Render();

        const auto firstColour = std::find_if(f.device->draws.begin(), f.device->draws.end(), [](const RecordedDraw& draw) { return draw.pipeline->GetDesc().colorAttachment; });
        ASSERT_NE(firstColour, f.device->draws.end());
        EXPECT_TRUE(IsSky(*firstColour));
        EXPECT_EQ(firstColour->depthTextures[1], nullptr);
    }

    TEST(Renderer3DEnvironmentTest, TheSkyIsDrawnWhenEveryInstanceIsCulledAndNoPassOpensWithoutAnInstance) {
        EnvironmentFixture f;
        f.scene.environment = f.MakeEnvironment();
        f.scene.instances[0].model = Mat4::Translation(Vec3{0.0f, 0.0f, 50.0f});  // behind a camera at +Z that looks to -Z
        f.Render();
        EXPECT_EQ(f.device->draws.size(), 1u);
        EXPECT_EQ(CountSkyDraws(*f.device), 1u);

        f.scene.instances.clear();
        f.device->commands.clear();
        f.Render();
        EXPECT_TRUE(f.device->commands.empty());
    }

    TEST(Renderer3DEnvironmentTest, TheSkyPipelineIsMadeForTheFormatOfThePass) {
        EnvironmentFixture f;
        f.scene.environment = f.MakeEnvironment();
        f.Render();
        EXPECT_EQ(f.device->draws[0].pipeline->GetDesc().colorFormat, ColorFormat::Output);

        f.scene.post = PostSettings{Tonemap::Aces, 1.0f};
        f.Render();
        ASSERT_TRUE(IsSky(f.device->draws[0]));
        EXPECT_EQ(f.device->draws[0].pipeline->GetDesc().colorFormat, ColorFormat::Rgba16Float);
        EXPECT_EQ(f.device->draws[0].pipeline->GetDesc().depthFormat, DepthFormat::Depth32Float);
        EXPECT_FALSE(f.device->draws[0].pipeline->GetDesc().depthTest);
        EXPECT_FALSE(f.device->draws[0].pipeline->GetDesc().depthWrite);
    }

    TEST(Renderer3DEnvironmentTest, ARefusedSkyPipelineLeavesTheClearColourAndOneWarning) {
        EnvironmentFixture f;
        LogRecorder log;
        f.device->refusePipeline = [](const PipelineDesc& desc) { return desc.shader == ShaderIds::sky; };
        f.scene.environment = f.MakeEnvironment();
        f.Render();
        f.Render();

        EXPECT_EQ(CountSkyDraws(*f.device), 0u);
        EXPECT_EQ(f.device->draws.size(), 1u) << "the instance is drawn";
        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Warning, {"Renderer3D", "sky"}), 1u);
    }

}  // namespace BECore::Tests
