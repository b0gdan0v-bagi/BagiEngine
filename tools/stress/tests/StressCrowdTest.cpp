#include <BECore/GameManager/CoreManager.h>
#include <BECore/Model/GltfImport.h>
#include <BECore/Renderer/Gpu/GpuTypes.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Scene/Spatial/AnimatorComponent.h>
#include <BECore/Scene/Spatial/Camera3DComponent.h>
#include <BECore/Scene/Spatial/ModelRendererComponent.h>
#include <BECore/Scene/Spatial/SceneSpatialSystem.h>
#include <Common/AllocCheck.h>
#include <Common/LogRecorder.h>
#include <Common/RecordingGpuDevice.h>
#include <Common/TestFiles.h>
#include <CoreSDL/ImageFile.h>
#include <Stress/Components/StressCrowdComponent.h>
#include <Stress/CrowdField.h>
#include <Stress/StressNames.h>
#include <gtest/gtest.h>
#include <tests/StressSceneFixture.h>

namespace BECore::Stress::Tests {

    namespace {

        using BECore::Tests::RecordingGpuDevice;

        constexpr uint32_t kCount = 5;
        // The draws of a frame: the crowd and the floor, each into the shadow map and into the picture
        constexpr size_t kShadowedDraws = 4;
        constexpr size_t kUnshadowedDraws = 2;
        constexpr float kAspect = 16.0f / 9.0f;
        // Of the figure's body: a box a joint, and the two boxes of its last level of detail
        constexpr uint32_t kBoxIndices = 36;
        constexpr uint32_t kFullIndices = 19 * kBoxIndices;
        constexpr uint32_t kLastLevelIndices = 2 * kBoxIndices;

    }  // namespace

    class StressCrowdTest : public StressSceneFixture {
    protected:
        void TearDown() override {
            StressSceneFixture::TearDown();
            CoreManager::GetResourceManager().ClearCache();
        }

        void StartCrowd(const Vector<String>& more = {}) {
            CoreManager::GetResourceManager().ClearCache();
            Vector<String> arguments{"--stress-scene=crowd", Format("--stress-count={}", kCount)};
            arguments.insert(arguments.end(), more.begin(), more.end());
            StartGame(arguments);
            ASSERT_EQ(_manager->GetActiveScene()->GetName(), StressNames::crowd);
            _device = New<RecordingGpuDevice>();
            _renderer->SetGpuDevice(_device);
            _renderer->SetImageDecoder(&DecodePngOrJpegImage);
            // The app's own content is not mounted in the test environment: the figures are read from the sources
            const auto crowd = Field("StressCrowd").GetComponent<StressCrowdComponent>();
            crowd->SetModelSources(PoolString::Intern(ShippedModel("crowd_figure.glb").View()), PoolString::Intern(ShippedModel("crowd_figure_lod.glb").View()));
            crowd->SetLutSource(PoolString::Intern((ShippedSceneConfig().Parent().Parent() / "assets" / "textures" / "stress_grade_lut.png").View()));
        }

        /// The shaders of the draws of one more frame, one name for each run of draws of the same shader
        Vector<PoolString> ShaderRunsOfAFrame() {
            const size_t before = _device->draws.size();
            Update();
            Draw();
            Vector<PoolString> shaders;
            for (size_t draw = before; draw < _device->draws.size(); ++draw) {
                const PoolString shader = _device->draws[draw].pipeline->GetDesc().shader;
                if (shaders.empty() || shaders.back() != shader) {
                    shaders.push_back(shader);
                }
            }
            return shaders;
        }

        static Path ShippedModel(const char* name) {
            return ShippedSceneConfig().Parent().Parent() / "assets" / "models" / name;
        }

        /// The instances of the draws of one more frame that take @p indices indices each, in both passes
        size_t InstancesOfIndices(uint32_t indices) {
            const size_t before = _device->draws.size();
            Update();
            Draw();
            size_t instances = 0;
            for (size_t draw = before; draw < _device->draws.size(); ++draw) {
                if (_device->draws[draw].indexCount == indices) {
                    instances += _device->draws[draw].instanceCount;
                }
            }
            return instances;
        }

        auto Characters() const {
            return Field("StressCrowd").GetChildren();
        }

        SceneSpatialSystem& System() const {
            return *GetScene("StressCrowd").FindSystem<SceneSpatialSystem>();
        }

        /// The instances the draws of one more frame take, in both passes
        size_t InstancesOfAFrame() {
            const size_t before = _device->draws.size();
            Update();
            Draw();
            size_t instances = 0;
            for (size_t draw = before; draw < _device->draws.size(); ++draw) {
                instances += _device->draws[draw].instanceCount;
            }
            return instances;
        }

        /// Moves the first character where neither the camera nor the light sees it; after the first update, which makes the crowd
        void SendOneCharacterFarAway() {
            Characters()[0]->GetComponent<TransformComponent>()->SetPosition(Vec3{1000.0f, 0.0f, 0.0f});
        }

        size_t DrawsOfAFrame() {
            const size_t before = _device->draws.size();
            Update();
            Draw();
            return _device->draws.size() - before;
        }

        IntrusivePtr<RecordingGpuDevice> _device;
    };

    TEST_F(StressCrowdTest, TheWholeCrowdIsOneDrawInEachPass) {
        StartCrowd();

        ASSERT_EQ(DrawsOfAFrame(), kShadowedDraws);

        EXPECT_TRUE(_device->errors.empty()) << _device->errors.front().c_str();
        size_t crowdDraws = 0;
        for (const auto& draw : _device->draws) {
            crowdDraws += draw.instanceCount == kCount ? 1 : 0;
        }
        EXPECT_EQ(crowdDraws, 2u);
        EXPECT_TRUE(_renderer->calls.empty()) << "no 2D: the counters of a run are the 3D draws alone";
    }

    TEST_F(StressCrowdTest, WithoutTheShadowThereIsNoMap) {
        StartCrowd({"--stress-no-shadow"});

        EXPECT_EQ(DrawsOfAFrame(), kUnshadowedDraws);
    }

    TEST_F(StressCrowdTest, WithoutThePostFlagTheCameraKeepsWhatTheSceneFileSays) {
        StartCrowd();

        const Vector<PoolString> shaders = ShaderRunsOfAFrame();

        for (const PoolString shader : shaders) {
            EXPECT_NE(shader, ShaderIds::tonemapAces);
        }
        EXPECT_EQ(Node("StressCrowd", "Camera"_intern).GetComponent<Camera3DComponent>()->_tonemap, Tonemap::None);
        EXPECT_EQ(Node("StressCrowd", "Camera"_intern).GetComponent<Camera3DComponent>()->_ambientOcclusionStrength, 0.0f);
    }

    TEST_F(StressCrowdTest, UnderThePostFlagTheCameraDrawsThroughEveryStepInTheOrderOfThePostChain) {
        BECore::Tests::LogRecorder log;
        StartCrowd({"--stress-post=all"});

        const Vector<PoolString> shaders = ShaderRunsOfAFrame();
        LogEvent::Flush();

        EXPECT_EQ(log.Count(LogLevel::Error, {}), 0u) << "the table is found and a strip";
        EXPECT_TRUE(_device->errors.empty());
        ASSERT_GE(shaders.size(), 6u);
        const size_t firstPost = shaders.size() - 6;
        EXPECT_EQ(shaders[firstPost - 1], ShaderIds::motionBlurGather) << "the camera's fields ask for it";
        EXPECT_EQ(shaders[firstPost - 5], ShaderIds::depthOfFieldComposite) << "and for the depth of field";
        EXPECT_NE(std::find(shaders.begin(), shaders.end(), PoolString(ShaderIds::temporalResolve)), shaders.end()) << "and so for the anti-aliasing";
        EXPECT_EQ(shaders[firstPost], ShaderIds::bloomThreshold);
        EXPECT_EQ(shaders[firstPost + 3], ShaderIds::tonemapAces);
        EXPECT_EQ(shaders[firstPost + 4], ShaderIds::colorGradeLutVignette);
        EXPECT_EQ(shaders[firstPost + 5], ShaderIds::fxaa);
    }

    TEST_F(StressCrowdTest, UnderTheAntiAliasingFlagEveryAnimatedCharacterWritesItsOwnMotion) {
        StartCrowd({"--stress-post=taa"});
        ShaderRunsOfAFrame();
        const size_t before = _device->draws.size();

        ShaderRunsOfAFrame();

        EXPECT_TRUE(_device->errors.empty()) << _device->errors.front().c_str();
        size_t moved = 0;
        for (size_t draw = before; draw < _device->draws.size(); ++draw) {
            if (_device->draws[draw].pipeline->GetDesc().shader == PoolString(ShaderIds::objectMotionSkinned)) {
                moved += _device->draws[draw].instanceCount;
            }
        }
        EXPECT_EQ(moved, kCount);
    }

    TEST_F(StressCrowdTest, TheTonemapAloneIsOnePassAfterTheLitOne) {
        StartCrowd({"--stress-post=tonemap"});

        const Vector<PoolString> shaders = ShaderRunsOfAFrame();

        ASSERT_FALSE(shaders.empty());
        EXPECT_EQ(shaders.back(), ShaderIds::tonemapAces);
        EXPECT_EQ(std::count(shaders.begin(), shaders.end(), ShaderIds::tonemapAces), 1);
    }

    TEST_F(StressCrowdTest, TheViewOfThePostFlagIsDrawnThoughNoCameraHasAFieldForIt) {
        StartCrowd({"--stress-post=normals"});

        const Vector<PoolString> shaders = ShaderRunsOfAFrame();

        ASSERT_FALSE(shaders.empty());
        EXPECT_EQ(shaders.back(), ShaderIds::sceneNormalView);
    }

    TEST_F(StressCrowdTest, TheOcclusionFlagIsTheCamerasAndItsPassesAreRecorded) {
        StartCrowd({"--stress-ao=low"});

        const Vector<PoolString> shaders = ShaderRunsOfAFrame();

        const auto camera = Node("StressCrowd", "Camera"_intern).GetComponent<Camera3DComponent>();
        EXPECT_GT(camera->_ambientOcclusionStrength, 0.0f);
        EXPECT_EQ(camera->_ambientOcclusionQuality, AmbientOcclusionQuality::Low);
        EXPECT_TRUE(_device->errors.empty());
        EXPECT_NE(std::find(shaders.begin(), shaders.end(), PoolString(ShaderIds::ambientOcclusionBlur)), shaders.end());
    }

    TEST_F(StressCrowdTest, ACharacterOutOfViewIsLeftOutOfBothPasses) {
        StartCrowd();
        Update();
        SendOneCharacterFarAway();

        EXPECT_EQ(InstancesOfAFrame(), 2 * kCount) << "the floor and the others, once per pass";
    }

    TEST_F(StressCrowdTest, WithoutCullingACharacterOutOfViewIsDrawn) {
        StartCrowd({"--stress-no-culling"});
        Update();
        SendOneCharacterFarAway();

        EXPECT_EQ(InstancesOfAFrame(), 2 * (kCount + 1));
    }

    TEST_F(StressCrowdTest, TheFigureWithLevelsImportsCleanWithTwoLevelsOfFewerTriangles) {
        const Vector<uint8_t> file = BECore::Tests::ReadFileBytes(ShippedModel("crowd_figure_lod.glb"));

        const std::expected<ModelData, String> model = ImportGlb({file.data(), file.size()});

        ASSERT_TRUE(model.has_value()) << model.error().c_str();
        EXPECT_TRUE(model->warnings.empty()) << model->warnings.front().c_str();
        ASSERT_EQ(model->lods.size(), 1u);
        const ModelLod& lod = model->lods.front();
        ASSERT_EQ(lod.levels.size(), 2u);
        EXPECT_EQ(lod.screenSizes.back(), 0.0f) << "no character is ever dropped";
        const auto indicesOf = [&model](const ModelNode& node) { return model->meshes[*node.mesh].primitives.front().mesh.indices.size(); };
        size_t shown = 0;
        for (const ModelNode& node : model->nodes) {
            if (node.lod) {
                shown = indicesOf(node);
            }
        }
        EXPECT_EQ(shown, kFullIndices);
        EXPECT_LT(indicesOf(model->nodes[lod.levels[0]]), shown);
        EXPECT_LT(indicesOf(model->nodes[lod.levels[1]]), indicesOf(model->nodes[lod.levels[0]]));
    }

    TEST_F(StressCrowdTest, UnderTheLodFlagASmallCharacterIsDrawnInALowerLevel) {
        StartCrowd({"--stress-lod"});

        EXPECT_EQ(InstancesOfIndices(kFullIndices), 2 * kCount) << "a crowd this small is near enough for the whole figure";
        Characters()[0]->GetComponent<TransformComponent>()->SetScale(Vec3{0.01f, 0.01f, 0.01f});

        EXPECT_EQ(InstancesOfIndices(kLastLevelIndices), 2u) << "the last level, once per pass";
        EXPECT_EQ(InstancesOfIndices(kFullIndices), 2 * (kCount - 1));
    }

    TEST_F(StressCrowdTest, TheCharactersAndTheirPosesFollowTheCount) {
        StartCrowd();
        Update();
        Draw();
        const uint32_t buffers = _device->buffersCreated;
        const uint32_t textures = _renderer->texturesCreated;

        for (const uint32_t count : {9u, 2u}) {
            SetCount(count);
            Update();
            Draw();
            EXPECT_EQ(Characters().size(), count);
            const Vector<MeshInstance>& instances = System().GetFilledScene().instances;
            ASSERT_EQ(instances.size(), count + 1) << "and the floor";
            Vector<const Mat4*> palettes;
            for (const MeshInstance& instance : instances) {
                if (!instance.joints.empty()) {
                    palettes.push_back(instance.joints.data());
                }
            }
            ASSERT_EQ(palettes.size(), count);
            EXPECT_NE(palettes[0], palettes[1]) << "a pose of its own";
        }

        EXPECT_TRUE(_device->errors.empty());
        EXPECT_EQ(_device->buffersCreated, buffers);
        EXPECT_EQ(_renderer->texturesCreated, textures);
    }

    TEST_F(StressCrowdTest, EveryCharacterPlaysWhatItsPlaceSaysWithinItsReach) {
        BECore::Tests::LogRecorder log;
        StartCrowd();
        Update();

        for (int frame = 0; frame < 64; ++frame) {
            Update();
            for (uint32_t i = 0; i < kCount; ++i) {
                const auto renderer = Characters()[i]->GetComponent<ModelRendererComponent>();
                const auto& bounds = renderer->GetPoseBounds();
                ASSERT_TRUE(bounds.has_value()) << i;
                constexpr float kSlack = 0.1f;  // a foot that swings dips a little under the floor
                EXPECT_LE(std::max({-bounds->min.x, bounds->max.x, -bounds->min.z, bounds->max.z}), kCrowdFigureReach) << i;
                EXPECT_GE(bounds->min.y, -kSlack) << i;
                EXPECT_LE(bounds->max.y, kCrowdFigureHeight) << i;
            }
        }

        for (uint32_t i = 0; i < kCount; ++i) {
            const auto animator = Characters()[i]->GetComponent<AnimatorComponent>();
            const CrowdPlacement placement = PlaceCharacter(i, kCount);
            EXPECT_EQ(animator->_clip, placement.walks ? PoolString("walk"_intern) : PoolString("idle"_intern)) << i;
            ASSERT_EQ(animator->_layers.size(), placement.waves ? 1u : 0u) << i;
        }
        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Error, {}), 0u) << "every clip and joint named is in the figure";
        EXPECT_EQ(log.Count(LogLevel::Warning, {}), 0u);
    }

    TEST_F(StressCrowdTest, TheCameraSeesTheWholeCrowdWhateverItsSize) {
        StartCrowd();
        Update();
        Draw();
        const Camera3D& camera = System().GetFilledScene().camera;
        const Mat4 viewProjection = camera.ProjectionMatrix(kAspect) * camera.ViewMatrix();

        for (const uint32_t count : {1u, 4u, 50u, 2000u}) {
            for (uint32_t i = 0; i < count; ++i) {
                const CrowdPlacement placement = PlaceCharacter(i, count);
                const float reach = placement.scale * kCrowdFigureReach;
                for (uint32_t corner = 0; corner < 8; ++corner) {
                    const Vec3 offset{(corner & 1) != 0 ? reach : -reach, (corner & 2) != 0 ? placement.scale * kCrowdFigureHeight : 0.0f, (corner & 4) != 0 ? reach : -reach};
                    const Vec3 point = placement.position + offset;
                    const Vec4 clip = viewProjection * Vec4{point.x, point.y, point.z, 1.0f};
                    ASSERT_GT(clip.w, 0.0f);
                    ASSERT_LE(std::abs(clip.x), clip.w) << count << " " << i;
                    ASSERT_LE(std::abs(clip.y), clip.w) << count << " " << i;
                }
            }
        }
    }

    TEST_F(StressCrowdTest, ASteadyFrameAllocatesNothing) {
        StartCrowd();
        Update();
        Draw();  // the draw is the recording device's: it allocates per command
        Update();
        System().Fill(*_renderer);

        BECore::Tests::ExpectNoAllocations([&] {
            for (int frame = 0; frame < 64; ++frame) {
                Update();
                System().Fill(*_renderer);
            }
        });
    }

}  // namespace BECore::Stress::Tests
