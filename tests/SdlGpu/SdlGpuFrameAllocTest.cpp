#include <BECore/Memory/MemTag.h>
#include <Common/AllocCheck.h>
#include <Common/GpuSkinningCases.h>
#include <SDL3/SDL_stdinc.h>
#include <SdlGpu/SdlGpuTestSupport.h>
#include <cstdio>
#include <cstdlib>
#include <gtest/gtest-spi.h>

namespace BECore::Tests {

    namespace {

        constexpr uint32_t kWarmupFrames = 60;
        constexpr uint32_t kWindowFrames = 16;
        constexpr uint32_t kWindows = 8;
        constexpr int kNoDeviceExitCode = 77;
        // The whole size, and a picture drawn smaller and stretched over the output
        constexpr Array<float, 2> kRenderScales{1.0f, 0.5f};

        // A shadow pass, a lit pass with frame instances and a skinned mesh (a storage block), a 2D draw over them and the present
        void ExpectSteadyFramesWithoutAllocations(SdlGpuRendererBackend& backend) {
            IGpuDevice* device = backend.GetGpuDevice();
            ASSERT_NE(device, nullptr);
            GpuPass::SkinnedQuads quad;
            quad.Add({0.0f, 0.5f}, {0.4f, 0.25f}, {1, 0, 0, 0}, {1.0f, 0.0f, 0.0f, 0.0f}, 1.0f);
            const IntrusivePtr<Mesh> skinned = Mesh::CreateSkinned(*device, {quad.vertices.data(), quad.vertices.size()}, {quad.indices.data(), quad.indices.size()});
            const IntrusivePtr<Mesh> floor = Mesh::Create(*device, QuadData(-2.0f, -1.0f, 2.0f, 1.0f, 0.0f));
            ASSERT_TRUE(skinned && floor);

            const Vector<Mat4> pose{Mat4::Identity(), Mat4::Translation(Vec3{0.5f, 0.0f, 0.0f})};
            Scene3D scene;
            scene.light.direction = Vec3{0.0f, -1.0f, -1.0f};
            scene.light.shadow = DirectionalShadow{.radius = 3.0f, .resolution = 256};
            scene.instances.push_back(MeshInstance{floor.Get(), Material{}, Mat4::Identity()});
            scene.instances.push_back(MeshInstance{skinned.Get(), Material{}, Mat4::Identity(), {pose.data(), pose.size()}});
            Renderer3D renderer3D;

            const auto frame = [&] {
                backend.BeginFrame(Color{0, 0, 0, 255});
                const std::expected<void, String> drawn = renderer3D.Render(backend, scene, PassDesc{});
                EXPECT_TRUE(drawn.has_value()) << drawn.error().c_str();
                backend.DrawFilledRect(2.0f, 2.0f, 8.0f, 8.0f, Color{255, 255, 255, 255});
                backend.Present();
            };
            for (const float renderScale : kRenderScales) {
                scene.renderScale = renderScale;
                for (uint32_t index = 0; index < kWarmupFrames; ++index) {
                    frame();
                }

                // SDL grows a pool (a tracking array, a descriptor cache) when the GPU falls behind, at any frame; what every steady frame
                // allocates is in every window, so one window without is enough
                uint64_t fewest = UINT64_MAX;
                for (uint32_t window = 0; window < kWindows && fewest != 0; ++window) {
                    const uint64_t driverBefore = AllocTracker::GetTagTotals(MemTag::Driver).count;
                    const AllocCount allocated = CountAllocations([&] {
                        for (uint32_t index = 0; index < kWindowFrames; ++index) {
                            frame();
                        }
                    });
                    const uint64_t driver = AllocTracker::GetTagTotals(MemTag::Driver).count - driverBefore;
                    fewest = std::min(fewest, allocated.count - driver);
                }
                EXPECT_EQ(fewest, 0u) << "allocations of " << kWindowFrames << " frames besides the driver's, in the quietest of " << kWindows << " windows, at the render scale " << renderScale;
            }
            backend.WaitIdle();
        }

        [[noreturn]] void RunSteadyFramesAndExit() {
            // The process of a death test reports no failure by itself: they go to stderr, which the parent shows
            ::testing::TestPartResultArray results;
            const ::testing::ScopedFakeTestPartResultReporter reporter(::testing::ScopedFakeTestPartResultReporter::INTERCEPT_ALL_THREADS, &results);
            ForEachSdlGpuBackend(GpuPass::kWidth, GpuPass::kHeight, [](SdlGpuRendererBackend& backend, SdlGpuDriver) { ExpectSteadyFramesWithoutAllocations(backend); }, false);
            bool failed = false;
            bool noDevice = false;
            for (int index = 0; index < results.size(); ++index) {
                const ::testing::TestPartResult& result = results.GetTestPartResult(index);
                noDevice = noDevice || result.skipped();
                if (result.failed()) {
                    failed = true;
                    std::fprintf(stderr, "%s:%d: %s\n", result.file_name(), result.line_number(), result.message());
                }
            }
            std::fflush(nullptr);
            std::_Exit(failed ? EXIT_FAILURE : noDevice ? kNoDeviceExitCode : EXIT_SUCCESS);
        }

    }  // namespace

    // What the frameworks below the single SDL calls allocate is under MemTag::Driver; whatever else a steady frame allocates is the
    // engine's own or a call that lacks the tag
    TEST(SdlGpuFrameAllocTest, ASteadyFrameAllocatesNothingButTheDriversBlocks) {
        if constexpr (!AllocTracker::kEnabled) {
            GTEST_SKIP() << kNoAllocTracker;
        }
        // The frames run in a process of their own, without SDL's debug mode: the validation layers allocate inside calls that otherwise do
        // not. Metal keeps its layer for the life of a process once a device was made in debug mode, as those of the other cases are, and
        // the new process inherits the variable SDL turned it on with
        SDL_unsetenv_unsafe("MTL_DEBUG_LAYER");
        GTEST_FLAG_SET(death_test_style, "threadsafe");
        // Only the other process learns whether there is a device: one made here without debug mode would leave Metal's layer off for
        // every later case of this process
        bool noDevice = false;
        const auto passedOrNoDevice = [&noDevice](int status) {
            noDevice = ::testing::ExitedWithCode(kNoDeviceExitCode)(status);
            return noDevice || ::testing::ExitedWithCode(EXIT_SUCCESS)(status);
        };
        EXPECT_EXIT(RunSteadyFramesAndExit(), passedOrNoDevice, "");
        for (const SdlGpuDriver driver : kSdlGpuDrivers) {
            noDevice = noDevice && SdlGpuDriverPresence(driver).MayBeAbsent(SdlGpuRendererBackend::DriverName(driver));
        }
        if (noDevice) {
            GTEST_SKIP() << kNoSdlGpuDeviceMessage;
        }
    }

}  // namespace BECore::Tests
