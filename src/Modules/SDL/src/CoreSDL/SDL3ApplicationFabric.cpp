#include "SDL3ApplicationFabric.h"

#include <BECore/Application/ApplicationConfig.h>
#include <BECore/Audio/AudioManager.h>
#include <BECore/Audio/NullAudioBackend.h>
#include <BECore/Clipboard/Clipboard.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Device/Device.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/MainWindow/MainWindowManager.h>
#include <BECore/Reflection/AbstractFactory.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Renderer/RendererManager.h>
#include <BECore/Scenario/ScenarioControl.h>
#include <CoreSDL/SDLAudioBackend.h>
#include <CoreSDL/SDLClipboard.h>
#include <CoreSDL/SDLDeviceBackend.h>
#include <CoreSDL/SDLEventsProvider.h>
#include <CoreSDL/SDLMainWindow.h>
#include <CoreSDL/SDLScreenshot.h>
#include <CoreSDL/SDLUtils.h>
#include <Events/EventsProviderManager.h>
#include <Generated/SDL3ApplicationFabric.gen.hpp>

namespace BECore {

    namespace {

        constexpr StringView kSdlRendererName = "SDLRendererBackend";
        constexpr StringView kSdlAudioName = "SDLAudioBackend";
        constexpr StringView kVulkanRendererName = "VulkanRendererBackend";
        constexpr StringView kSdlGpuApiRendererName = "SdlGpuRendererBackend";

        /// The one line a runner greps (`tools/control/app_process.py`, BACKEND_UNAVAILABLE_MARKER) to tell "this machine lacks the backend" from a crash
        void LogBackendUnavailable(RenderBackendChoice backend, StringView reason) {
            LOG_ERROR("Backend '{}' is not available on this machine: {}", RenderBackendName(backend), reason);
        }

        /// The backend AudioConfig names (empty: SDL's); one that is not registered or does not open leaves the game silent, never stopped
        /// @p silent: a run nobody sees plays to SDL's dummy driver, so the person at the machine hears nothing out of nowhere
        void CreateAudio(bool silent) {
            AudioManager& audio = CoreManager::GetAudio();
            const String& configured = audio.GetSettings()._backend;
            const StringView name = configured.empty() ? kSdlAudioName : StringView(configured);
            IntrusivePtr<IAudioBackend> backend = AbstractFactory<IAudioBackend>::GetInstance().Create(name);
            if (!backend) {
                LOG_ERROR("AudioConfig: backend '{}' is not available in this build", name);
            } else if (auto* sdl = dynamic_cast<SDLAudioBackend*>(backend.Get())) {
                sdl->SetHeadless(silent);
            }
            audio.SetBackend(std::move(backend));
            if (!audio.GetBackend()) {
                audio.SetBackend(New<NullAudioBackend>());
            }
        }

    }  // namespace

    bool SDL3ApplicationFabric::Create(const ApplicationConfig& config, const ApplicationOptions& options) {
        BE_PROFILE_SCOPE("SDL3ApplicationFabric::Create");
        if (config._path.empty()) {
            LOG_ERROR("ApplicationConfig: no path (the window config of SDL3ApplicationFabric)");
            return false;
        }

        auto window = BECore::New<SDLMainWindow>();
        window->SetHeadless(options.headless);
        window->SetHeadlessSimulation(options.windowSize, options.density);
        // The window is made before the renderer: one that draws over Metal must not be started with SDL_WINDOW_VULKAN
        const bool configNamesSdlGpuApi = !options.headless && config._renderer == kSdlGpuApiRendererName;
        window->SetStartOptions(options.hiddenWindow, SDLUtils::WindowBackendFor(options.backend, configNamesSdlGpuApi));
        const bool explicitBackend = options.backend != RenderBackendChoice::Auto;
        if (!window->Initialize(config._path)) {
            if (explicitBackend) {
                LogBackendUnavailable(options.backend, "the window cannot be created, the error above says why");
            }
            return false;
        }
        CoreManager::GetInstance().GetMainWindowManager().SetMainWindow(window);

        // Headless drawing is the SDL software renderer; the Vulkan backend without a window serves the GPU tests only
        StringView rendererTypeName = options.headless || config._renderer.empty() ? kSdlRendererName : StringView(config._renderer);
        if (options.backend == RenderBackendChoice::Vulkan) {
            rendererTypeName = kVulkanRendererName;
        } else if (options.backend == RenderBackendChoice::SdlGpuApi) {
            rendererTypeName = kSdlGpuApiRendererName;
        } else if (explicitBackend) {
            rendererTypeName = kSdlRendererName;
        }
        if (options.headless) {
            LOG_INFO("Headless: no window, drawing with {}", rendererTypeName);
        }

        // A backend the command line asked for is a measurement of that backend: only the config's choice falls back
        const StringView fallbackName = options.headless || explicitBackend ? StringView() : StringView(config._fallbackRenderer);
        const bool canFallBack = !fallbackName.empty() && fallbackName != rendererTypeName;

        auto renderer = AbstractFactory<IRenderer>::GetInstance().Create(rendererTypeName);
        // A name that is not registered, e.g. VulkanRendererBackend in a build without ENGINE_WITH_VULKAN
        const bool registered = static_cast<bool>(renderer);
        if (!registered && !canFallBack) {
            LOG_ERROR("ApplicationConfig: renderer '{}' is not available in this build", rendererTypeName);
            if (explicitBackend) {
                LogBackendUnavailable(options.backend, Format("'{}' is not registered in this build", rendererTypeName));
            }
            return false;
        }
        bool started = false;
        if (registered) {
            renderer->SetUncapped(options.hiddenWindow);
            started = renderer->Initialize(*window);
        }
        if (!started) {
            if (explicitBackend) {
                LogBackendUnavailable(options.backend, "the renderer cannot be created, the error above says why");
                return false;
            }
            if (!canFallBack) {
                return false;
            }
            // No error line: a page that falls back is a healthy one, and the browser smoke fails on an error
            LOG_WARNING("ApplicationConfig: renderer '{}' {}, drawing with the fallback '{}'", rendererTypeName, registered ? "cannot start on this machine" : "is not available in this build",
                        fallbackName);
            renderer = AbstractFactory<IRenderer>::GetInstance().Create(fallbackName);
            if (!renderer) {
                LOG_ERROR("ApplicationConfig: fallback renderer '{}' is not available in this build", fallbackName);
                return false;
            }
            renderer->SetUncapped(options.hiddenWindow);
            if (!renderer->Initialize(*window)) {
                return false;
            }
        }
        CoreManager::GetRendererManager().SetRenderer(std::move(renderer));
        RegisterScreenshotControl(CoreManager::GetControlService());
        CoreManager::GetScenarios().SetPictureCodec(MakeScenarioPictureCodec());
        CreateAudio(options.IsUnseen());  // after the window: its clean-up handler runs before the window quits SDL

        auto sdlEventsProvider = BECore::New<SDLEventsProvider>();
        if (!sdlEventsProvider->Initialize()) {
            return false;
        }
        CoreManager::GetEventsProviderManager().RegisterProvider(sdlEventsProvider);
        // A headless run (the dummy driver) keeps the clipboard in the memory of SDL, so a control smoke does not touch the system one
        CoreManager::GetClipboard().SetBackend(MakePlatformClipboardBackend());
        if (!options.headless) {
            CoreManager::GetDevice().SetBackend(New<SDLDeviceBackend>(!options.hiddenWindow));  // a headless run has no screen and vibrates nothing
        }

        return true;
    }

}  // namespace BECore
