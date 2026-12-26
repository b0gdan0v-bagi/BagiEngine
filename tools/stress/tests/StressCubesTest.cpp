#include <BECore/Renderer/Gpu/GpuTypes.h>
#include <BECore/Renderer/Render3D/RenderQuality.h>
#include <BECore/Renderer/Render3D/Renderer3DConstants.h>
#include <BECore/Utils/ScopeGuard.h>
#include <Common/AllocCheck.h>
#include <Common/LogRecorder.h>
#include <Common/RecordingGpuDevice.h>
#include <Stress/StressNames.h>
#include <gtest/gtest.h>
#include <tests/StressSceneFixture.h>

namespace BECore::Stress::Tests {

    namespace {

        using BECore::Tests::GpuCommandKind;
        using BECore::Tests::RecordingGpuDevice;
        using BECore::Tests::RecordingRenderer;

        constexpr size_t kCount = 5;
        constexpr size_t kInstances = kCount + 1;  // the cubes, then the floor
        // The draws of a frame: everything into the shadow map as one mesh, then the cubes and the floor apart, since their textures differ
        constexpr size_t kShadowedDraws = 3;
        constexpr size_t kUnshadowedDraws = 2;
        constexpr size_t kLitCubes = 1;
        constexpr size_t kLitFloor = 2;

    }  // namespace

    class StressCubesTest : public StressSceneFixture {
    protected:
        void StartCubes(const Vector<String>& more = {}) {
            Vector<String> arguments{"--stress-scene=cubes", "--stress-count=5"};
            arguments.insert(arguments.end(), more.begin(), more.end());
            StartGame(arguments);
            ASSERT_EQ(_manager->GetActiveScene()->GetName(), StressNames::cubes);
        }

        IntrusivePtr<RecordingGpuDevice> GiveADevice() {
            IntrusivePtr<RecordingGpuDevice> device = New<RecordingGpuDevice>();
            _renderer->SetGpuDevice(device);
            return device;
        }

        /// The draws of one more frame
        size_t DrawsOfAFrame(const RecordingGpuDevice& device) {
            const size_t before = device.draws.size();
            Update();
            Draw();
            return device.draws.size() - before;
        }

        static Mat4 ModelOf(const RecordingGpuDevice& device, size_t draw, uint32_t instance) {
            return device.draws[draw].InstanceAs<InstanceData>(instance).model;
        }

        /// The shaders of the draws from @p first on, one name for each run of draws of the same shader (a bloom has several passes of each kind)
        static Vector<PoolString> ShaderRunsFrom(const RecordingGpuDevice& device, size_t first) {
            Vector<PoolString> shaders;
            for (size_t draw = first; draw < device.draws.size(); ++draw) {
                const PoolString shader = device.draws[draw].pipeline->GetDesc().shader;
                if (shaders.empty() || shaders.back() != shader) {
                    shaders.push_back(shader);
                }
            }
            return shaders;
        }

        /// The passes of one more frame, as ShaderRunsFrom() names them
        Vector<PoolString> ShadersOfAFrame(const RecordingGpuDevice& device) {
            const size_t before = device.draws.size();
            Update();
            Draw();
            return ShaderRunsFrom(device, before);
        }

        /// The instances of the draws of @p device from @p first on
        static size_t InstancesFrom(const RecordingGpuDevice& device, size_t first) {
            size_t instances = 0;
            for (size_t draw = first; draw < device.draws.size(); ++draw) {
                instances += device.draws[draw].instanceCount;
            }
            return instances;
        }
    };

    TEST_F(StressCubesTest, EveryCubeAndTheFloorIsDrawnIntoTheShadowMapAndThenIntoThePicture) {
        StartCubes();
        const auto device = GiveADevice();

        Update();
        Draw();

        EXPECT_TRUE(device->errors.empty()) << device->errors.front().c_str();
        const auto passes = device->CommandsOf(GpuCommandKind::BeginPass);
        ASSERT_EQ(passes.size(), 2u);
        EXPECT_FALSE(passes[0]->pass.colorAttachment) << "the shadow map first";
        EXPECT_TRUE(passes[1]->pass.colorAttachment);
        ASSERT_EQ(device->draws.size(), kShadowedDraws);
        EXPECT_EQ(device->draws[0].instanceCount, kInstances);
        ASSERT_EQ(device->draws[kLitCubes].instanceCount, kCount);
        ASSERT_EQ(device->draws[kLitFloor].instanceCount, 1u);
        for (uint32_t i = 0; i < kCount; ++i) {
            EXPECT_EQ(ModelOf(*device, 0, i), ModelOf(*device, kLitCubes, i)) << "casts from where it is drawn";
        }
        EXPECT_EQ(ModelOf(*device, 0, kCount), ModelOf(*device, kLitFloor, 0));
        for (const auto& draw : device->draws) {
            EXPECT_EQ(draw.vertexBuffer, device->draws.front().vertexBuffer) << "one mesh";
        }
        EXPECT_TRUE(_renderer->calls.empty()) << "no 2D: the counters of a run are the 3D draws alone";
    }

    TEST_F(StressCubesTest, WithoutTheShadowThereIsNoMap) {
        StartCubes({"--stress-no-shadow"});
        const auto device = GiveADevice();

        EXPECT_EQ(DrawsOfAFrame(*device), kUnshadowedDraws);

        EXPECT_EQ(InstancesFrom(*device, 0), kInstances);
        EXPECT_EQ(device->CommandsOf(GpuCommandKind::BeginPass).size(), 1u);
        EXPECT_EQ(device->depthTexturesCreated, 1u) << "the screen's alone";
    }

    TEST_F(StressCubesTest, TheInstancesFollowTheCountAndNothingIsMadeTwice) {
        StartCubes();
        const auto device = GiveADevice();
        EXPECT_EQ(DrawsOfAFrame(*device), kShadowedDraws);
        const uint32_t buffers = device->buffersCreated;
        const uint32_t pipelines = device->pipelinesCreated;
        const uint32_t depthTextures = device->depthTexturesCreated;
        const uint32_t textures = _renderer->texturesCreated;

        for (const uint32_t count : {9u, 2u, 0u}) {
            SetCount(count);
            const size_t first = device->draws.size();
            EXPECT_EQ(DrawsOfAFrame(*device), count > 0 ? kShadowedDraws : kUnshadowedDraws) << count;
            EXPECT_EQ(InstancesFrom(*device, first), 2 * (count + 1)) << count;
        }

        EXPECT_TRUE(device->errors.empty());
        EXPECT_EQ(device->buffersCreated, buffers);
        EXPECT_EQ(device->pipelinesCreated, pipelines);
        EXPECT_EQ(device->depthTexturesCreated, depthTextures);
        EXPECT_EQ(_renderer->texturesCreated, textures);
    }

    TEST_F(StressCubesTest, TheQualityLevelLimitsTheShadowMapAndTheRenderSizeInBothDirections) {
        RenderQuality& quality = CoreManager::GetRenderQuality();
        const QualityLevel before = quality.GetLevel();
        const ScopeGuard restore([&] { quality.SetLevel(before); });
        quality.SetLevel(QualityLevel::High);
        StartCubes();
        const auto device = GiveADevice();
        const auto output = static_cast<uint32_t>(_renderer->GetOutputWidth());
        // The shadow map and the picture's width of one more frame
        const auto sizesOfAFrame = [&] {
            const size_t first = device->CommandsOf(GpuCommandKind::BeginPass).size();
            Update();
            Draw();
            const auto passes = device->CommandsOf(GpuCommandKind::BeginPass);
            const IRenderTarget* const picture = passes[first + 1]->pass.target;
            return MakePair(passes[first]->pass.depth->texture->GetWidth(), picture != nullptr ? picture->GetWidth() : output);
        };
        const auto own = sizesOfAFrame();
        ASSERT_EQ(own.second, output);

        quality.SetLevel(QualityLevel::Low);
        const RenderQualityLimits& low = quality.GetLimits();
        const auto limited = sizesOfAFrame();

        EXPECT_LT(low._shadowResolution, own.first);
        EXPECT_EQ(limited.first, low._shadowResolution);
        EXPECT_EQ(limited.second, static_cast<uint32_t>(std::lround(static_cast<float>(output) * low._renderScale)));
        EXPECT_EQ(device->draws.back().pipeline->GetDesc().shader, ShaderIds::upscale);

        quality.SetLevel(QualityLevel::High);

        EXPECT_EQ(sizesOfAFrame(), own);
        EXPECT_NE(device->draws.back().pipeline->GetDesc().shader, ShaderIds::upscale);
        EXPECT_TRUE(device->errors.empty()) << device->errors.front().c_str();
    }

    TEST_F(StressCubesTest, TheCubesTurnWithTheGameClockAndTheFloorStays) {
        StartCubes();
        const auto device = GiveADevice();
        Update();
        Draw();

        Draw();  // the same moment
        Update();
        Draw();

        ASSERT_EQ(device->draws.size(), 3 * kShadowedDraws);
        for (uint32_t i = 0; i < kCount; ++i) {
            EXPECT_EQ(ModelOf(*device, kShadowedDraws + kLitCubes, i), ModelOf(*device, kLitCubes, i));
            EXPECT_NE(ModelOf(*device, 2 * kShadowedDraws + kLitCubes, i), ModelOf(*device, kLitCubes, i));
        }
        EXPECT_EQ(ModelOf(*device, 2 * kShadowedDraws + kLitFloor, 0), ModelOf(*device, kLitFloor, 0));
    }

    TEST_F(StressCubesTest, EveryCubeIsInThePicture) {
        StartCubes({"--stress-no-shadow"});
        const auto device = GiveADevice();

        for (const uint32_t count : {1u, 4u, 400u}) {
            SetCount(count);
            const size_t first = device->draws.size();
            Update();
            Draw();
            ASSERT_EQ(device->draws.size(), first + kUnshadowedDraws);
            ASSERT_EQ(device->draws[first].instanceCount, count);
            for (uint32_t i = 0; i < count; ++i) {
                const Mat4 toClip = device->draws[first].ConstantsAs<FrameConstants>(ConstantsSlot::Frame).viewProjection * ModelOf(*device, first, i);
                for (int corner = 0; corner < 8; ++corner) {
                    const Vec4 clip = toClip * Vec4{(corner & 1) != 0 ? 0.5f : -0.5f, (corner & 2) != 0 ? 0.5f : -0.5f, (corner & 4) != 0 ? 0.5f : -0.5f, 1.0f};
                    ASSERT_GT(clip.w, 0.0f);
                    ASSERT_LE(std::abs(clip.x), clip.w) << i << " of " << count;
                    ASSERT_LE(std::abs(clip.y), clip.w) << i << " of " << count;
                }
            }
        }
    }

    TEST_F(StressCubesTest, InAWorldOfViewsTheCubesOutOfViewAreLeftOutAndCounted) {
        constexpr uint32_t kWide = 400;
        StartCubes({"--stress-world=4"});
        const auto device = GiveADevice();
        SetCount(kWide);
        Update();
        _renderer->TakeRenderCounters();  // what was counted before this frame

        Draw();

        const RenderCounters counters = _renderer->TakeRenderCounters();
        EXPECT_GT(counters.culledInstances, 0u) << "the field reaches past the view";
        EXPECT_GT(counters.culledShadowInstances, kWide / 2) << "and most of it is out of the light's box";
        const size_t instances = 2 * (kWide + 1);  // the cubes and the floor, once per pass
        EXPECT_EQ(InstancesFrom(*device, 0) + counters.culledInstances + counters.culledShadowInstances, instances);
    }

    TEST_F(StressCubesTest, WithoutCullingTheWholeWorldIsDrawn) {
        constexpr uint32_t kWide = 400;
        StartCubes({"--stress-world=4", "--stress-no-culling"});
        const auto device = GiveADevice();
        SetCount(kWide);
        Update();
        _renderer->TakeRenderCounters();  // what was counted before this frame

        Draw();

        const RenderCounters counters = _renderer->TakeRenderCounters();
        EXPECT_EQ(counters.culledInstances, 0u);
        EXPECT_EQ(counters.culledShadowInstances, 0u);
        EXPECT_EQ(InstancesFrom(*device, 0), 2 * (kWide + 1));
    }

    TEST_F(StressCubesTest, ASteadyUpdateAllocatesNothing) {
        StartCubes();
        const auto device = GiveADevice();
        Update();
        Draw();  // the draw is the recording device's: it allocates per command

        BECore::Tests::ExpectNoAllocations([&] {
            for (int frame = 0; frame < 16; ++frame) {
                Update();
            }
        });
    }

    TEST_F(StressCubesTest, ARendererThatCannotDrawThreeDIsNamedOnceAndDrawsNothing) {
        StartCubes();
        BECore::Tests::LogRecorder log;

        for (int frame = 0; frame < 3; ++frame) {
            Update();
            Draw();
        }
        LogEvent::Flush();

        EXPECT_EQ(log.Count(LogLevel::Error, {"StressCubesComponent", "the recording renderer has no GPU device set"}), 1u);
        EXPECT_TRUE(_renderer->calls.empty());
    }

    TEST_F(StressCubesTest, AnotherRendererGetsCubesOfItsOwnAtItsFirstDraw) {
        StartCubes();
        const auto first = GiveADevice();
        Update();
        Draw();

        _renderer = New<RecordingRenderer>();
        CoreManager::GetRendererManager().SetRenderer(_renderer);
        const auto second = GiveADevice();
        Draw();

        EXPECT_EQ(first->GetRefCount(), 1) << "nothing of the cubes holds the old device";
        EXPECT_EQ(second->draws.size(), kShadowedDraws);
        EXPECT_TRUE(second->errors.empty());
    }

    TEST_F(StressCubesTest, WithoutThePostFlagThePictureGoesStraightIntoTheOutput) {
        StartCubes();
        const auto device = GiveADevice();

        const Vector<PoolString> shaders = ShadersOfAFrame(*device);

        EXPECT_EQ(shaders.size(), 2u) << "the shadow map and the lit draws";
        EXPECT_EQ(device->CommandsOf(GpuCommandKind::BeginPass).size(), 2u);
    }

    TEST_F(StressCubesTest, TheTonemapAloneIsOnePassAfterTheLitOne) {
        StartCubes({"--stress-post=tonemap"});
        const auto device = GiveADevice();

        const Vector<PoolString> shaders = ShadersOfAFrame(*device);

        EXPECT_TRUE(device->errors.empty());
        ASSERT_EQ(shaders.size(), 3u);
        EXPECT_EQ(shaders.back(), ShaderIds::tonemapAces);
        EXPECT_EQ(device->CommandsOf(GpuCommandKind::BeginPass).size(), 3u) << "shadow, lit into the float target, tonemap";
    }

    // The step alone shows nothing to measure: it needs a surface to reflect, which the scene makes of its floor
    TEST_F(StressCubesTest, UnderTheReflectionStepTheFloorAloneReflects) {
        StartCubes({"--stress-post=ssr"});
        const auto device = GiveADevice();

        const Vector<PoolString> shaders = ShadersOfAFrame(*device);

        EXPECT_TRUE(device->errors.empty()) << device->errors.front().c_str();
        EXPECT_EQ(eastl::count(shaders.begin(), shaders.end(), PoolString(ShaderIds::lit3DReflectInstanced)), 1);
        const auto reflected =
            eastl::find_if(device->draws.begin(), device->draws.end(), [](const auto& draw) { return draw.pipeline->GetDesc().shader == PoolString(ShaderIds::lit3DReflectInstanced); });
        ASSERT_NE(reflected, device->draws.end());
        EXPECT_EQ(reflected->instanceCount, 1u) << "the cubes are rough";
    }

    TEST_F(StressCubesTest, EveryStepIsRecordedInTheOrderOfThePostChain) {
        StartCubes({"--stress-post=all"});
        const auto device = GiveADevice();

        const Vector<PoolString> shaders = ShadersOfAFrame(*device);

        EXPECT_TRUE(device->errors.empty()) << device->errors.front().c_str();
        ASSERT_GE(shaders.size(), 8u);
        const size_t firstPost = shaders.size() - 6;
        EXPECT_EQ(shaders[firstPost - 1], ShaderIds::motionBlurGather) << "the bloom reads the blurred picture";
        EXPECT_EQ(shaders[firstPost - 5], ShaderIds::depthOfFieldComposite) << "the motion blur is of the focused picture";
        const auto resolve = eastl::find(shaders.begin(), shaders.end(), PoolString(ShaderIds::temporalResolve));
        const auto blur = eastl::find(shaders.begin(), shaders.end(), PoolString(ShaderIds::depthOfFieldPrefilter));
        EXPECT_LT(resolve - shaders.begin(), blur - shaders.begin()) << "the anti-aliasing is ahead of the other steps";
        EXPECT_EQ(shaders[firstPost], ShaderIds::bloomThreshold);
        EXPECT_EQ(shaders[firstPost + 1], ShaderIds::bloomDownsample);
        EXPECT_EQ(shaders[firstPost + 2], ShaderIds::bloomUpsample);
        EXPECT_EQ(shaders[firstPost + 3], ShaderIds::tonemapAces);
        EXPECT_EQ(shaders[firstPost + 4], ShaderIds::colorGradeLutVignette) << "the table and the vignette in one pass";
        EXPECT_EQ(shaders[firstPost + 5], ShaderIds::fxaa) << "last: it reads display values";
    }

    TEST_F(StressCubesTest, TheTurningCubesWriteTheirOwnMotionAndTheFloorDoesNot) {
        StartCubes({"--stress-post=motion"});
        const auto device = GiveADevice();
        ShadersOfAFrame(*device);
        const auto movedInstances = [&device](size_t first) {
            size_t instances = 0;
            for (size_t draw = first; draw < device->draws.size(); ++draw) {
                if (device->draws[draw].pipeline->GetDesc().shader == PoolString(ShaderIds::objectMotion)) {
                    instances += device->draws[draw].instanceCount;
                }
            }
            return instances;
        };
        size_t before = device->draws.size();

        ShadersOfAFrame(*device);

        EXPECT_TRUE(device->errors.empty()) << device->errors.front().c_str();
        EXPECT_EQ(movedInstances(before), kCount);

        before = device->draws.size();
        Draw();

        EXPECT_EQ(movedInstances(before), kCount) << "drawn again in the same game frame, it is the same moment";
    }

    TEST_F(StressCubesTest, TheDepthOfFieldIsFourPassesBetweenTheLitOneAndTheTonemap) {
        StartCubes({"--stress-post=dof"});
        const auto device = GiveADevice();

        const Vector<PoolString> shaders = ShadersOfAFrame(*device);

        EXPECT_TRUE(device->errors.empty()) << device->errors.front().c_str();
        ASSERT_EQ(shaders.size(), 7u);
        EXPECT_EQ(shaders[2], ShaderIds::depthOfFieldPrefilter);
        EXPECT_EQ(shaders[3], ShaderIds::depthOfFieldGather);
        EXPECT_EQ(shaders[4], ShaderIds::depthOfFieldFill);
        EXPECT_EQ(shaders[5], ShaderIds::depthOfFieldComposite);
        EXPECT_EQ(shaders[6], ShaderIds::tonemapAces);
    }

    TEST_F(StressCubesTest, AViewIsOnePassInThePlaceOfThePictureAndItsSteps) {
        StartCubes({"--stress-post=all,depth"});
        const auto device = GiveADevice();

        const Vector<PoolString> shaders = ShadersOfAFrame(*device);

        EXPECT_TRUE(device->errors.empty());
        ASSERT_EQ(shaders.size(), 3u);
        EXPECT_EQ(shaders.back(), ShaderIds::sceneDepthView);
    }

    TEST_F(StressCubesTest, TheOcclusionFlagPutsItsPassesBeforeTheLitDrawsWithNoTonemap) {
        StartCubes({"--stress-ao=medium"});
        const auto device = GiveADevice();

        const Vector<PoolString> shaders = ShadersOfAFrame(*device);

        EXPECT_TRUE(device->errors.empty()) << device->errors.front().c_str();
        // The first run of the shadow shader is the shadow map and the depth pass from the camera in one
        const Vector<PoolString> expected{ShaderIds::shadowDepth3DInstanced, ShaderIds::ambientOcclusion, ShaderIds::ambientOcclusionBlur, ShaderIds::lit3DShadowedInstanced};
        EXPECT_EQ(shaders, expected);
        EXPECT_EQ(device->CommandsOf(GpuCommandKind::BeginPass).size(), 5u) << "shadow, depth, occlusion, blur, lit";
    }

    TEST_F(StressCubesTest, TheOcclusionIsOfTheQualityAskedForOverANewCount) {
        StartCubes({"--stress-ao=high"});
        const auto device = GiveADevice();
        ShadersOfAFrame(*device);
        SetCount(9);
        const size_t before = device->draws.size();

        ShadersOfAFrame(*device);

        const auto occlusion = std::find_if(device->draws.begin() + static_cast<std::ptrdiff_t>(before), device->draws.end(),
                                            [](const auto& draw) { return draw.pipeline->GetDesc().shader == PoolString(ShaderIds::ambientOcclusion); });
        ASSERT_NE(occlusion, device->draws.end());
        EXPECT_EQ(occlusion->template ConstantsAs<AmbientOcclusionConstants>(ConstantsSlot::Frame).depthStep, 1.0f) << "High works at the picture's size";
    }

    TEST_F(StressCubesTest, TheColourTableIsMadeOnceNotPerFrame) {
        StartCubes({"--stress-post=lut"});
        const auto device = GiveADevice();
        const Vector<PoolString> first = ShadersOfAFrame(*device);
        ASSERT_EQ(first.size(), 4u);
        EXPECT_EQ(first.back(), ShaderIds::colorGradeLut);
        const uint32_t textures = _renderer->texturesCreated;

        SetCount(9);
        for (int frame = 0; frame < 3; ++frame) {
            ShadersOfAFrame(*device);
        }

        EXPECT_EQ(_renderer->texturesCreated, textures) << "not made again by a frame or a new count";
    }

}  // namespace BECore::Stress::Tests
