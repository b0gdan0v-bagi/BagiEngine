#include <BECore/GameManager/CoreManager.h>
#include <BECore/Profiler/FrameStats/FrameStatsCollector.h>
#include <CoreWebGpu/WebGpuFrameTimer.h>
#include <WebGpu/WebGpuTestSupport.h>

namespace BECore::Tests {

    namespace {

        constexpr uint32_t kSide = 1024;
        // Enough overdraw that the span is far above what a browser rounds a timestamp to (100 us)
        constexpr int kLayers = 200;
        // The answers come frames later, and a loaded machine may be slow with them
        constexpr int kMaxFrames = 300;

        // Frames of @p body until one carries a GPU time, which is returned; 0 when none did
        double MeasureFrames(WebGpuRendererBackend& backend, FunctionRef<void()> body) {
            FrameStatsCollector& stats = CoreManager::GetFrameStats();
            for (int frame = 0; frame < kMaxFrames; ++frame) {
                stats.BeginFrame();
                backend.BeginFrame(Color{0, 0, 0, 255});
                body();
                backend.EndFrame();
                backend.Present();
                stats.EndFrame(backend.TakeRenderCounters(), {});
                if (const double gpuMs = stats.GetLast()->gpuMs; gpuMs > 0.0) {
                    return gpuMs;
                }
                backend.WaitIdle();
                emscripten_sleep(1);
            }
            return 0.0;
        }

        void DrawLayers(WebGpuRendererBackend& backend) {
            for (int layer = 0; layer < kLayers; ++layer) {
                backend.DrawFilledRect(0.0f, 0.0f, static_cast<float>(kSide), static_cast<float>(kSide), Color{255, 255, 255, 8});
            }
        }

        bool HasTimestamps(WebGpuRendererBackend& backend) {
            return wgpuDeviceHasFeature(backend.GetDevice(), WGPUFeatureName_TimestampQuery) != 0;
        }

    }  // namespace

    // Times left in a query by an older frame must stay below the floor through a frame that wrote none
    TEST(WebGpuFrameTimerTest, AFrameWithNoQueryWrittenKeepsTheFloor) {
        constexpr Array<uint64_t, 2> kWritten{2'000'000, 3'000'000};
        constexpr Array<uint64_t, 2> kUnwritten{0, 0};
        constexpr Array<uint64_t, 2> kOlder{500'000, 900'000};
        uint64_t floor = 0;

        ASSERT_TRUE(WebGpuFrameTimer::SpanOf(kWritten, floor));
        EXPECT_FALSE(WebGpuFrameTimer::SpanOf(kUnwritten, floor));
        EXPECT_FALSE(WebGpuFrameTimer::SpanOf(kOlder, floor));
        // Older times alone are a clock that started again, so the next frame counts them
        EXPECT_TRUE(WebGpuFrameTimer::SpanOf(kOlder, floor));
    }

    // The upper bound is what a stale or unscaled timestamp breaks: the GPU cannot have spent longer on a frame than the case has run
    TEST(WebGpuFrameTimerTest, AFrameReportsTheSpanTheGpuSpentOnIt) {
        WithWebGpuBackend(kSide, kSide, [](WebGpuRendererBackend& backend) {
            if (!HasTimestamps(backend)) {
                GTEST_SKIP() << "the device has no timestamp-query";
            }
            const double start = emscripten_get_now();
            const double gpuMs = MeasureFrames(backend, [&backend] { DrawLayers(backend); });
            EXPECT_GT(gpuMs, 0.0);
            EXPECT_LT(gpuMs, emscripten_get_now() - start);
        });
    }

    // More passes than the timer has queries for, the drawing one last
    TEST(WebGpuFrameTimerTest, AFrameOfManyPassesIsStillMeasured) {
        WithWebGpuBackend(kSide, kSide, [](WebGpuRendererBackend& backend) {
            if (!HasTimestamps(backend)) {
                GTEST_SKIP() << "the device has no timestamp-query";
            }
            constexpr int kTargetPasses = 100;
            constexpr uint32_t kTargetSide = 16;
            const IntrusivePtr<IRenderTarget> target = backend.CreateRenderTarget(kTargetSide, kTargetSide);
            ASSERT_TRUE(target);
            const double gpuMs = MeasureFrames(backend, [&backend, &target] {
                for (int pass = 0; pass < kTargetPasses; ++pass) {
                    backend.SetRenderTarget(target.Get());
                    backend.UnsetRenderTarget();
                }
                DrawLayers(backend);
            });
            EXPECT_GT(gpuMs, 0.0);
        });
    }

}  // namespace BECore::Tests
