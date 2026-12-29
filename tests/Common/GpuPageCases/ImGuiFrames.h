#pragma once

#include <BECore/Renderer/IRenderer.h>
#include <BECore/Utils/FunctionRef.h>
#include <Common/FrameCapture.h>
#include <Events/RenderEvents.h>
#include <cstdint>
#include <gtest/gtest.h>
#include <imgui.h>

/// What the ImGui cases of the pages share: an ImGui context wired by the events the application's ImGui widget emits, and a frame of it
namespace BECore::Tests::ImGuiCases {

    inline constexpr uint32_t kWindowWidth = 160;
    inline constexpr uint32_t kWindowHeight = 128;
    inline const Color kBackground{0, 0, 0, 255};
    inline const Color kTargetTop{200, 60, 20, 255};

    /// Lives inside the body of WithWindowBackend(): the backend leaves ImGui before it is destroyed
    class ScopedImGui {
    public:
        ScopedImGui() {
            ImGui::CreateContext();
            ImGui::GetIO().IniFilename = nullptr;
            RenderEvents::ImGuiInitEvent::Emit();
        }
        ~ScopedImGui() {
            RenderEvents::ImGuiShutdownEvent::Emit();
            EXPECT_FALSE(ImGui::GetIO().BackendPlatformUserData);
            ImGui::DestroyContext();
        }
        ScopedImGui(const ScopedImGui&) = delete;
        ScopedImGui& operator=(const ScopedImGui&) = delete;
    };

    inline ImTextureID ToTextureId(void* handle) {
        return static_cast<ImTextureID>(reinterpret_cast<uintptr_t>(handle));
    }

    /// The captured pixels of a frame whose ImGui part @p draw makes into the background draw list, after @p engineDraws. @p adjust changes
    /// the draw data ImGui made before the backend takes it
    inline PixelBuffer CaptureImGuiFrame(
        IRenderer& renderer, FunctionRef<void(ImDrawList& list)> draw, FunctionRef<void()> engineDraws = [] {}, FunctionRef<void(ImDrawData& drawData)> adjust = [](ImDrawData&) {}) {
        return CaptureFrame(renderer, kBackground, [&] {
            engineDraws();
            RenderEvents::ImGuiNewFrameEvent::Emit();
            ImGui::NewFrame();
            draw(*ImGui::GetBackgroundDrawList());
            ImGui::Render();
            adjust(*ImGui::GetDrawData());
            RenderEvents::ImGuiRenderEvent::Emit();
        });
    }

}  // namespace BECore::Tests::ImGuiCases
