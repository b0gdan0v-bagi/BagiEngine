#include "ImGuiWidget.h"

#include <BECore/Control/ControlService.h>
#include <BECore/File/File.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/MainWindow/IMainWindow.h>
#include <BECore/Profiler/FrameStats/FrameStatsCollector.h>
#include <BECore/Reflection/IDeserializer.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Time/Time.h>
#include <CoreSDL/SDLMainWindow.h>
#ifdef __EMSCRIPTEN__
#include <CoreSDL/SDLWebTextInput.h>
#endif
#include <Events/ApplicationEvents.h>
#include <Events/RenderEvents.h>
#include <Events/SDLEvents.h>
#include <Generated/ImGuiWidget.gen.hpp>
#if BE_WITH_EDITOR
#include <Widgets/EditorLayout/EditorSettings.h>
#endif
#include <Widgets/ImGuiLayoutText.h>
#include <Widgets/ImGuiTheme.h>
#include <backends/imgui_impl_sdl3.h>
#include <imgui.h>
#include <imgui_internal.h>

namespace BECore {

    namespace {

        /// A dock layout of a few dozen windows is some KB; a larger file is not ours and is left to ImGui
        constexpr size_t kMaxIniBytes = size_t{1} << 20;

        constexpr StringView kIniFileName = "imgui.ini";

        /// Settings are keyed by the hash of a window's name, and the Config Editor became `Config Editor###ConfigEditor` when it turned into a panel asset: an
        /// ini of the old build would float it (and keep it floating, ImGui writes the new section back). So the ini is renamed in memory before ImGui reads it.
        void MigrateLegacyIniWindowNames(const Path& iniPath) {
            if (!GetFileInfo(iniPath)) {
                return;
            }
            const std::expected<String, String> text = ReadTextFile(iniPath, kMaxIniBytes);
            if (!text) {
                LOG_WARNING("ImGui: cannot read '{}': {}; the layout is left as it is", iniPath.View(), text.error());
                return;
            }
            const String migrated = MigrateLegacyWindowNames(*text);
            if (migrated == *text) {
                return;
            }
            // NewFrame loads the file itself only while SettingsLoaded is false, and asserts if settings were loaded by hand without the flag
            ImGui::LoadIniSettingsFromMemory(migrated.c_str(), migrated.size());
            ImGui::GetCurrentContext()->SettingsLoaded = true;
        }

    }  // namespace

    float ImGuiFrameSeconds(bool manualClock, double clockDelta, float backendDelta) {
        if (!manualClock) {
            return backendDelta;
        }
        return std::max(static_cast<float>(clockDelta), kMinImGuiFrameSeconds);
    }

    Path ImGuiIniPath() {
#if BE_WITH_EDITOR
        const Path directory = EditorUserDirectory();
        return directory.Empty() ? Path{} : directory / kIniFileName;
#else
        return CoreManager::GetFileSystem().GetRootPath() / "config" / kIniFileName;
#endif
    }

    ImGuiWidget::~ImGuiWidget() {
        Destroy();
    }

    bool ImGuiWidget::Initialize(IDeserializer& /*deserializer*/) {
        BE_PROFILE_SCOPE("ImGuiWidget::Initialize");
        if (_isInitialized) {
            return true;
        }

        SDL_Window* window = GetSDLWindow();
        if (!window) {
            return false;
        }

        if (!CoreManager::GetRenderer()) {
            return false;
        }

        IMGUI_CHECKVERSION();
        ImGui::CreateContext();
        ImGuiIO& io = ImGui::GetIO();
        // The ini is the dock layout the person left, which a run behind a window nobody sees neither restores nor replaces
        _iniFilePath = CoreManager::GetMainWindow()->IsUnattended() ? Path{} : ImGuiIniPath();
        if (_iniFilePath.Empty()) {
            io.IniFilename = nullptr;
        } else {
            // ImGui makes no folder for its file, and the one BAGI_EDITOR_DIR names may not be there yet
            if (const auto made = CreateDirectories(_iniFilePath.Parent().View()); !made) {
                LOG_WARNING("ImGui: the window layout is not kept: {}", made.error());
            }
            io.IniFilename = _iniFilePath.CStr();
            MigrateLegacyIniWindowNames(_iniFilePath);
        }
        io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
        io.ConfigFlags |= ImGuiConfigFlags_NavEnableGamepad;
        io.ConfigFlags |= ImGuiConfigFlags_ViewportsEnable;
        io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;

        ApplyImGuiTheme(ImGui::GetStyle(), 1.0f);

        _fonts = LoadImGuiFonts(io, _fontBuffers);
        SetActiveImGuiFonts(_fonts);
        _appliedWindowScale = 0.0f;

        RenderEvents::ImGuiInitEvent::Emit();

        _softKeyboard.Install();

        Subscribe<SDLEvents::SDLEventWrapper, &ImGuiWidget::OnSDLEvent>(this);
        Subscribe<RenderEvents::NewFrameEvent, &ImGuiWidget::OnNewFrame>(this);
        Subscribe<ApplicationEvents::ApplicationCleanUpEvent, &ImGuiWidget::Destroy>(this);

        _frameToken = CoreManager::GetFrameDemand().Hold(AnimationFrameClass::Interactive);
        _isInitialized = true;
        return true;
    }

    void ImGuiWidget::Draw() {
        BE_PROFILE_SCOPE("ImGuiWidget::Draw");
        if (!_isInitialized) {
            return;
        }

        ImGui::Render();
        // ImGui's draws reach the GPU through its own backend, past IRenderer's counters: the frame statistics get them as named counters
        if (const ImDrawData* drawData = ImGui::GetDrawData()) {
            int commands = 0;
            for (const ImDrawList* list : drawData->CmdLists) {
                commands += list->CmdBuffer.Size;
            }
            FrameStatsCollector& frameStats = CoreManager::GetFrameStats();
            frameStats.SetCounter("ImGui draw calls"_intern, static_cast<double>(commands));
            frameStats.SetCounter("ImGui triangles"_intern, static_cast<double>(drawData->TotalIdxCount / 3));
        }
        RenderEvents::ImGuiRenderEvent::Emit();

        const ImGuiIO& io = ImGui::GetIO();
        if (io.ConfigFlags & ImGuiConfigFlags_ViewportsEnable) {
            ImGui::UpdatePlatformWindows();
            ImGui::RenderPlatformWindowsDefault();
        }
    }

    void ImGuiWidget::Update() {}

    SDL_Window* ImGuiWidget::GetSDLWindow() {
        const auto& window = CoreManager::GetMainWindow();
        if (!window) {
            return nullptr;
        }

        auto* sdlWindow = dynamic_cast<SDLMainWindow*>(window.Get());
        if (!sdlWindow) {
            return nullptr;
        }
        return sdlWindow->GetSDLWindow();
    }

    void ImGuiWidget::Destroy() {
        if (!_isInitialized) {
            return;
        }

        // The Vulkan backend frees ImGui's descriptor pool and pipeline on ImGuiShutdownEvent: the GPU must be done with them
        if (const auto& renderer = CoreManager::GetRenderer()) {
            renderer->WaitIdle();
        }
        RenderEvents::ImGuiShutdownEvent::Emit();

        // The renderer shuts down the platform backend it started; DestroyContext asserts on one left running
        if (ImGui::GetIO().BackendPlatformUserData) {
            LOG_WARNING("ImGui: the renderer left the SDL3 platform backend running");
            ImGui_ImplSDL3_Shutdown();
        }
        _softKeyboard.Uninstall();
        SetActiveImGuiFonts({});
        ImGui::DestroyContext();
        _fonts = {};
        _fontBuffers = {};

        _isInitialized = false;
    }

    void ImGuiWidget::ApplyWindowScale() {
        const auto& window = CoreManager::GetMainWindow();
        if (!window) {
            return;
        }
        const float scale = FontScaleFor(window->GetDisplayScale(), window->GetPixelDensity());
        const ImGuiSizeProfile profile = GetActiveImGuiSizeProfile();
        if (scale == _appliedWindowScale && profile == _appliedProfile) {
            return;
        }
        _appliedWindowScale = scale;
        _appliedProfile = profile;
        ImGuiStyle& style = ImGui::GetStyle();
        style.FontScaleDpi = scale * GetImGuiFontFactor(profile);
        ApplyImGuiTheme(style, scale, profile);
    }

    void ImGuiWidget::OnNewFrame() {
        BE_PROFILE_SCOPE("ImGuiWidget::NewFrame");
        if (!_isInitialized) {
            return;
        }

        RenderEvents::ImGuiNewFrameEvent::Emit();
        ApplyWindowScale();
        ImGuiIO& io = ImGui::GetIO();
        io.DeltaTime = ImGuiFrameSeconds(CoreManager::GetControlService().IsManualClock(), CoreManager::GetTime().GetDeltaTime(), io.DeltaTime);
#ifdef __EMSCRIPTEN__
        // Before NewFrame, which reads the characters and keys the page's keyboard typed; the keyboard reaches ImGui's field, so no game gate holds it back
        PollWebTextInput(_webText, true);
#endif
        ImGui::NewFrame();
        if (_webText.TakeClosed() && io.WantTextInput) {
            ImGui::ClearActiveID();
        }
        // Before any window of the frame begins: a finger's drag is decided with the frame's input and before an item has read it
        _touchInput.Update(io);
        _softKeyboard.Update();
    }

    void ImGuiWidget::OnSDLEvent(const SDLEvents::SDLEventWrapper& event) const {
        if (!_isInitialized) {
            return;
        }

        if (ImGui_ImplSDL3_ProcessEvent(&event.event)) {
            ImGuiTouchInput::OnSDLEvent(ImGui::GetIO(), event.event);
        }
    }

}  // namespace BECore
