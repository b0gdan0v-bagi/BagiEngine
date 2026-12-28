#include <Common/GpuPageCases/GpuPageTestBackend.h>
#include <Common/GpuPageCases/ImGuiFrames.h>

// What the WebGPU backend alone has of ImGui; the cases of both pages are in Common/GpuPageCases/ImGuiTest.cpp

namespace BECore::Tests {

    using namespace ImGuiCases;

    // A submit that names a destroyed texture fails whole, so a texture released after it went into the draw list must not be drawn
    TEST(WebGpuImGuiTest, AnEngineTextureShowsAndOneReleasedBeforeTheRenderDrawsNothing) {
        GpuBackend::WithWindowBackend(kWindowWidth, kWindowHeight, [](IRenderer& renderer) {
            const ScopedImGui imgui;
            const Array<uint8_t, kPixelChannels> texel{kTargetTop.r, kTargetTop.g, kTargetTop.b, kTargetTop.a};
            const IntrusivePtr<ITexture> kept = renderer.CreateTexture(texel.data(), 1, 1);
            IntrusivePtr<ITexture> released = renderer.CreateTexture(texel.data(), 1, 1);
            ASSERT_TRUE(kept);
            ASSERT_TRUE(released);

            const PixelBuffer image = CaptureImGuiFrame(renderer, [&](ImDrawList& list) {
                list.AddImage(ToTextureId(released->GetNativeHandle()), ImVec2(48.0f, 8.0f), ImVec2(80.0f, 40.0f));
                list.AddImage(ToTextureId(kept->GetNativeHandle()), ImVec2(8.0f, 8.0f), ImVec2(40.0f, 40.0f));
                released = {};
            });

            ExpectPixel(image, 24, 24, kTargetTop);
            ExpectPixel(image, 64, 24, kBackground);
        });
    }

}  // namespace BECore::Tests
