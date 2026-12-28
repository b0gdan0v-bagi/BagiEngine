#include <BECore/Renderer/Render3D/Renderer3D.h>
#include <Common/AllocCheck.h>
#include <Common/LogRecorder.h>
#include <Common/RecordingGpuDevice.h>
#include <Common/RecordingRenderer.h>
#include <cmath>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr uint32_t kOutputWidth = 640;
        constexpr uint32_t kOutputHeight = 480;
        // Against the camera of a Camera3D, which looks from (0, 0, 5) at the origin: each thing is told apart by where it is along X
        constexpr float kSmoothX = 0.0f;
        constexpr float kRoughX = 1.0f;
        constexpr float kSeeThroughX = -1.0f;
        constexpr float kMappedX = 2.0f;
        constexpr float kSmooth = 0.1f;
        constexpr Color kSeeThrough{255, 255, 255, 128};

        /// A tonemapped scene of one smooth cube with the reflections on
        struct ReflectionFixture {
            explicit ReflectionFixture(IntrusivePtr<RecordingGpuDevice> gpu = New<RecordingGpuDevice>()) : device(std::move(gpu)) {
                renderer.width = static_cast<float>(kOutputWidth);
                renderer.height = static_cast<float>(kOutputHeight);
                renderer.SetGpuDevice(device);
                cube = Mesh::Create(*device, MakeUnitCube(), "cube"_intern);
                const Array<uint8_t, 4> pixel = {1, 2, 3, 4};
                picture = renderer.CreateTexture(pixel.data(), 1, 1);
                other = renderer.CreateTexture(pixel.data(), 1, 1);
                scene.light.direction = Vec3{-1.0f, -2.0f, -2.0f};
                scene.post.tonemap = Tonemap::Aces;
                scene.screenReflections.strength = 1.0f;
                AddCube(kSmoothX).material.roughness = kSmooth;
            }

            MeshInstance& AddCube(float x, Color tint = {255, 255, 255, 255}) {
                scene.instances.push_back(MeshInstance{cube.Get(), Material{{}, tint}, Mat4::Translation(Vec3{x, 0.0f, 0.0f})});
                return scene.instances.back();
            }

            void AddSeeThroughSet(float x) {
                const InstanceData data = InstanceBatches::MakeData(MeshInstance{cube.Get(), Material{}, Mat4::Translation(Vec3{x, 0.0f, 0.0f})});
                setBuffer = device->CreateBuffer({BufferUsage::Vertex, sizeof(InstanceData), {}}, {reinterpret_cast<const std::byte*>(&data), sizeof(InstanceData)});
                const Vec3 half{0.5f, 0.5f, 0.5f};
                group = InstanceGroup{Aabb{Vec3{x, 0.0f, 0.0f} - half, Vec3{x, 0.0f, 0.0f} + half}, 0, 1};
                scene.instanceSets.push_back(InstanceSet{cube.Get(), Material{{}, kSeeThrough}, setBuffer.Get(), {&group, 1}});
            }

            void Render() {
                device->commands.clear();
                device->draws.clear();
                device->NewFrame();
                const std::expected<void, String> rendered = renderer3D.Render(renderer, scene, PassDesc{});
                EXPECT_TRUE(rendered.has_value()) << (rendered ? "" : rendered.error().c_str());
                EXPECT_TRUE(device->errors.empty()) << device->errors.front().c_str();
            }

            /// The draws of the passes with a colour target, each as what it is and where along X
            Vector<String> Drawn() const {
                Vector<String> drawn;
                for (const RecordedDraw& draw : device->draws) {
                    const PipelineDesc& desc = draw.pipeline->GetDesc();
                    if (!desc.colorAttachment) {
                        continue;
                    }
                    const ShaderId shader = desc.shader;
                    if (shader == ShaderIds::screenReflectionDownsample) {
                        drawn.push_back(String("halve"));
                    } else if (shader == ShaderIds::screenReflectionCopy) {
                        drawn.push_back(String("copy"));
                    } else if (shader == ShaderIds::tonemapAces) {
                        drawn.push_back(String("tonemap"));
                    } else if (shader == ShaderIds::particle3D) {
                        drawn.push_back(String("billboard"));
                    } else if (shader == ShaderIds::decal3D) {
                        drawn.push_back(String("decals"));
                    } else {
                        const int x = static_cast<int>(std::lround((draw.InstanceAs<InstanceData>(0).model * Vec4{0.0f, 0.0f, 0.0f, 1.0f}).x));
                        const char* const what = shader == ShaderIds::lit3DReflectInstanced ? "reflect" : (draw.instanceBuffer != nullptr ? "set" : "mesh");
                        drawn.push_back(Format("{} {} x{}", what, x, draw.instanceCount));
                    }
                }
                return drawn;
            }

            Vector<const RecordedDraw*> ReflectionDraws() const {
                Vector<const RecordedDraw*> draws;
                for (const RecordedDraw& draw : device->draws) {
                    if (draw.pipeline->GetDesc().shader == ShaderIds::lit3DReflectInstanced) {
                        draws.push_back(&draw);
                    }
                }
                return draws;
            }

            Vector<const GpuCommand*> Passes() const {
                return device->CommandsOf(GpuCommandKind::BeginPass);
            }

            Vector<GpuCommandKind> Kinds() const {
                Vector<GpuCommandKind> kinds;
                for (const GpuCommand& command : device->commands) {
                    kinds.push_back(command.kind);
                }
                return kinds;
            }

            RecordingRenderer renderer;
            IntrusivePtr<RecordingGpuDevice> device;
            IntrusivePtr<Mesh> cube;
            IntrusivePtr<ITexture> picture;
            IntrusivePtr<ITexture> other;
            IntrusivePtr<IGpuBuffer> setBuffer;
            InstanceGroup group{};
            Scene3D scene;
            Renderer3D renderer3D;
        };

        const Vector<String> kChain{"halve", "halve", "halve", "halve", "copy", "copy", "copy", "copy", "copy"};

        Vector<String> Joined(std::initializer_list<StringView> before, std::initializer_list<StringView> after) {
            Vector<String> all;
            for (const StringView draw : before) {
                all.push_back(String(draw));
            }
            all.insert(all.end(), kChain.begin(), kChain.end());
            for (const StringView draw : after) {
                all.push_back(String(draw));
            }
            return all;
        }

    }  // namespace

    TEST(Renderer3DScreenReflectionTest, APictureWithNothingToReflectRecordsTheCommandsOfOneWithTheSettingOffAndMakesNoTarget) {
        ReflectionFixture f;
        const ScreenReflectionSettings on = f.scene.screenReflections;
        f.scene.screenReflections = {};
        f.Render();
        f.Render();
        const Vector<GpuCommandKind> off = f.Kinds();
        const uint32_t targets = f.renderer.colorTargetsMade;
        const uint32_t pipelines = f.device->pipelinesCreated;

        const auto expectToday = [&](const char* why) {
            f.Render();
            EXPECT_EQ(f.Kinds(), off) << why;
            EXPECT_TRUE(f.ReflectionDraws().empty()) << why;
            EXPECT_EQ(f.renderer.colorTargetsMade, targets) << why;
            EXPECT_EQ(f.device->pipelinesCreated, pipelines) << why;
        };

        f.scene.screenReflections = on;
        f.scene.instances[0].material.roughness = 0.9f;
        expectToday("only a rough surface");

        f.scene.instances[0].material.roughness = kSmooth;
        f.scene.screenReflections.thickness = 0.0f;
        expectToday("a setting that is not above 0");
    }

    TEST(Renderer3DScreenReflectionTest, SeeThroughAndFadingThingsAPictureWithoutATonemapAndAViewReflectNothing) {
        ReflectionFixture f;
        f.scene.instances[0].material.tint = kSeeThrough;
        f.AddCube(kRoughX).material.roughness = kSmooth;
        f.scene.instances.back().fade = 0.5f;
        f.Render();
        EXPECT_TRUE(f.ReflectionDraws().empty()) << "only a see-through and a fading one";
        EXPECT_EQ(f.renderer.colorTargetsMade, 1u);

        f.scene.instances[0].material.tint = Color{255, 255, 255, 255};
        f.scene.post.view = PostView::Depth;
        f.Render();
        EXPECT_TRUE(f.ReflectionDraws().empty()) << "a view in the picture's place";

        f.scene.post.view = PostView::Picture;
        f.scene.post.tonemap = Tonemap::None;
        f.Render();
        EXPECT_TRUE(f.ReflectionDraws().empty()) << "no tonemap";
        EXPECT_EQ(f.renderer.colorTargetsMade, 1u);
    }

    TEST(Renderer3DScreenReflectionTest, TheReflectionsLieBetweenTheOpaquePictureAndWhatIsSeeThrough) {
        ReflectionFixture f;
        MeshInstance& rough = f.AddCube(kRoughX);
        rough.material.texture = f.other;
        f.AddCube(kSeeThroughX, kSeeThrough).material.roughness = kSmooth;
        const Array<Billboard, 1> smoke{Billboard{.position = Vec3{0.0f, 0.0f, 2.0f}}};
        f.scene.billboardGroups.push_back(BillboardGroup{{smoke.data(), smoke.size()}});
        f.AddSeeThroughSet(kMappedX);

        f.Render();

        EXPECT_EQ(f.Drawn(), Joined({"mesh 0 x1", "mesh 1 x1"}, {"reflect 0 x1", "set 2 x1", "mesh -1 x1", "billboard", "tonemap"}));
        const auto passes = f.Passes();
        ASSERT_EQ(passes.size(), 9u);
        const PassDesc& lit = passes[0]->pass;
        const PassDesc& added = passes[6]->pass;
        const PassDesc& seeThrough = passes[7]->pass;
        EXPECT_EQ(added.target, lit.target);
        EXPECT_EQ(added.colorLoadOp, PassLoadOp::Load);
        EXPECT_FALSE(added.depth.has_value());
        EXPECT_EQ(seeThrough.target, lit.target);
        EXPECT_EQ(seeThrough.colorLoadOp, PassLoadOp::Load);
        ASSERT_TRUE(lit.depth.has_value());
        ASSERT_TRUE(seeThrough.depth.has_value());
        EXPECT_EQ(seeThrough.depth->loadOp, PassLoadOp::Load);
        EXPECT_EQ(seeThrough.depth->texture, lit.depth->texture);

        const RecordedDraw& reflected = *f.ReflectionDraws().front();
        EXPECT_EQ(reflected.pipeline->GetDesc().blend, BlendMode::Add);
        EXPECT_EQ(reflected.depthTextures[4], lit.depth->texture);
        EXPECT_EQ(reflected.targetTextures[5], passes[5]->pass.target) << "the atlas";
        EXPECT_EQ(reflected.samplings[6].wrap, (TextureWrapping{TextureWrap::Repeat, TextureWrap::Clamp})) << "the environment";
        const auto constants = reflected.ConstantsAs<ScreenReflectionConstants>(ConstantsSlot::Draw);
        EXPECT_EQ(constants.size.x, static_cast<float>(kOutputWidth));
        EXPECT_EQ(constants.size.y, static_cast<float>(kOutputHeight));
        EXPECT_EQ(constants.maps.x, 0.0f);
        EXPECT_EQ(constants.maps.y, 0.0f);
    }

    TEST(Renderer3DScreenReflectionTest, WithoutSeeThroughThingsThereIsNoPassBehindTheReflections) {
        ReflectionFixture f;

        f.Render();

        EXPECT_EQ(f.Drawn(), Joined({"mesh 0 x1"}, {"reflect 0 x1", "tonemap"}));
        EXPECT_EQ(f.Passes().size(), 8u);
    }

    TEST(Renderer3DScreenReflectionTest, ARoughSurfaceWithAMetallicRoughnessMapIsDrawnForTheMapMayMakeItSmooth) {
        ReflectionFixture f;
        MeshInstance& mapped = f.AddCube(kMappedX);
        mapped.material.metallicRoughnessMap = f.picture;
        mapped.material.doubleSided = true;

        f.Render();

        const auto draws = f.ReflectionDraws();
        ASSERT_EQ(draws.size(), 2u);
        EXPECT_EQ(draws[0]->pipeline->GetDesc().cullMode, CullMode::Back);
        EXPECT_EQ(draws[1]->pipeline->GetDesc().cullMode, CullMode::None);
        EXPECT_EQ(draws[1]->textures[2], f.picture.Get());
        EXPECT_EQ(draws[1]->ConstantsAs<ScreenReflectionConstants>(ConstantsSlot::Draw).maps.y, 1.0f);
    }

    TEST(Renderer3DScreenReflectionTest, DecalsAreLaidBeforeTheReflectionsAndWhatIsSeeThroughAfterThem) {
        ReflectionFixture f;
        f.AddCube(kRoughX).receiveDecals = false;
        f.AddCube(kSeeThroughX, kSeeThrough);
        Decal decal;
        decal.material.texture = f.picture;
        f.scene.decals.push_back(decal);

        f.Render();

        EXPECT_EQ(f.Drawn(), Joined({"mesh 0 x1", "decals", "mesh 1 x1"}, {"reflect 0 x1", "mesh -1 x1", "tonemap"}));
        EXPECT_EQ(f.Passes().size(), 11u);
    }

    TEST(Renderer3DScreenReflectionTest, ARefusedPipelineOrTargetLeavesThePictureWithoutReflectionsAndOneWarning) {
        for (const bool refusesPipeline : {true, false}) {
            ReflectionFixture f;
            f.scene.screenReflections = {};
            f.Render();
            f.Render();
            const Vector<GpuCommandKind> off = f.Kinds();
            if (refusesPipeline) {
                f.device->refusePipeline = [](const PipelineDesc& desc) { return desc.shader == ShaderIds::lit3DReflectInstanced; };
            } else {
                f.renderer.colorTargetLimit = f.renderer.colorTargetsMade;
            }
            f.scene.screenReflections.strength = 1.0f;
            LogRecorder log;

            f.Render();
            f.Render();
            LogEvent::Flush();

            EXPECT_EQ(f.Kinds(), off) << refusesPipeline;
            EXPECT_EQ(log.Count(LogLevel::Warning, {"reflections"}), 1u) << refusesPipeline;
        }
    }

    TEST(Renderer3DScreenReflectionTest, ReflectionsTurnedOffLetGoOfTheirTargets) {
        ReflectionFixture f;
        f.Render();
        const uint32_t withReflections = f.renderer.colorTargetsMade;

        f.scene.screenReflections.strength = 0.0f;
        f.Render();
        f.scene.screenReflections.strength = 1.0f;
        f.Render();

        // The atlas and its halvings again, not the picture's HDR target
        EXPECT_EQ(f.renderer.colorTargetsMade, withReflections + kScreenReflectionBlurLevels + 1);
    }

    TEST(Renderer3DScreenReflectionTest, ASteadyFrameAllocatesNothing) {
        const IntrusivePtr<QuietFrameDevice> quiet = New<QuietFrameDevice>();
        ReflectionFixture f(quiet);
        f.AddCube(kSeeThroughX, kSeeThrough);
        const auto picture = [&f] {
            f.scene.camera.position.x += 0.01f;
            ASSERT_TRUE(f.renderer3D.Render(f.renderer, f.scene, PassDesc{}).has_value());
        };
        for (int warm = 0; warm < 3; ++warm) {
            picture();
        }

        ExpectNoAllocations([&] {
            picture();
            picture();
        });
    }

}  // namespace BECore::Tests
