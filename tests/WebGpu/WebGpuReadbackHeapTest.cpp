#include <WebGpu/WebGpuTestSupport.h>
#include <cstddef>
#include <cstdint>
#include <malloc.h>

namespace BECore::Tests {

    namespace {

        constexpr uint32_t kSide = 256;
        constexpr size_t kPictureBytes = static_cast<size_t>(kSide) * kSide * kPixelChannels;
        // Lets what the first frames allocate once stay out of the measure
        constexpr int kWarmUpCaptures = 4;
        constexpr int kMeasuredCaptures = 16;
        // Room for what the heap does on its own, far below one leaked picture per measured capture
        constexpr size_t kAllowedGrowth = 2 * kPictureBytes;

        void CaptureAndDrop(WebGpuRendererBackend& backend) {
            const PixelBuffer image = CaptureFrame(backend, Color{}, [] {});
            EXPECT_EQ(image.rgba.size(), kPictureBytes);
        }

        size_t GetHeapBytesInUse() {
            return static_cast<size_t>(mallinfo().uordblks);
        }

    }  // namespace

    // The port answers a mapped range with a copy of it in the wasm heap, which a release of the buffer does not free
    TEST(WebGpuReadbackTest, RepeatedCapturesDoNotGrowTheHeap) {
        WithWebGpuBackend(kSide, kSide, [](WebGpuRendererBackend& backend) {
            for (int capture = 0; capture < kWarmUpCaptures; ++capture) {
                CaptureAndDrop(backend);
            }
            const size_t before = GetHeapBytesInUse();
            for (int capture = 0; capture < kMeasuredCaptures; ++capture) {
                CaptureAndDrop(backend);
            }
            const size_t after = GetHeapBytesInUse();
            EXPECT_LT(after, before + kAllowedGrowth) << "the heap grew by " << (after > before ? after - before : 0) << " bytes, a picture is " << kPictureBytes;
        });
    }

}  // namespace BECore::Tests
