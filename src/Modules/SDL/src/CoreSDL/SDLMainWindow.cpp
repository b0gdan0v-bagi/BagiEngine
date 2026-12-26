#include "SDLMainWindow.h"

#include <BECore/Config/ConfigManager.h>
#include <BECore/Cook/EditableConfigs.h>
#include <BECore/MainWindow/WindowTitle.h>
#include <BECore/Reflection/OpenDeserializer.h>
#include <BECore/Save/SaveStorage.h>
#include <BECore/Utils/ScopeGuard.h>
#include <CoreSDL/SDLUtils.h>
#include <CoreSDL/SDLWebCanvas.h>
#include <CoreSDL/SDLWebTextInput.h>
#include <CoreSDL/SDLWindowConfig.h>
#include <CoreSDL/SDLWindowFile.h>
#include <CoreSDL/ScopedHint.h>
#include <Events/ApplicationEvents.h>
#include <Events/SDLEvents.h>
#include <Generated/SDLWindowConfig.gen.hpp>
#include <Generated/SDLWindowFile.gen.hpp>
#include <cmath>
#ifdef __EMSCRIPTEN__
#include <emscripten/em_asm.h>
#endif
#ifdef SDL_PLATFORM_ANDROID
#include <jni.h>
#endif

namespace BECore {

    namespace {

        constexpr const char* kHeadlessVideoDriver = "dummy";
        constexpr int kOffscreenPosition = -16000;  // beyond any arrangement of displays

        // Here and not in a file of its own: a test executable links the module as a plain library, and only the objects it names are kept
        const EditableConfig<SDLWindowFile> kSDLWindowFile{{.stem = "SDLWindowConfig"}};

        bool IsSameRect(const Rect& a, const Rect& b) {
            return a.x == b.x && a.y == b.y && a.w == b.w && a.h == b.h;
        }

        /// The whole units that cover @p area
        SDL_Rect CoveringRect(const Rect& area) {
            const int left = static_cast<int>(std::floor(area.x));
            const int top = static_cast<int>(std::floor(area.y));
            return SDL_Rect{left, top, static_cast<int>(std::ceil(area.x + area.w)) - left, static_cast<int>(std::ceil(area.y + area.h)) - top};
        }

        /// Starts text input for a field that holds one line of names, codes or numbers: the platform must not correct or capitalize it
        bool StartPlainTextInput(SDL_Window* window, bool digitsOnly) {
            const SDL_PropertiesID properties = SDL_CreateProperties();
            SDL_SetNumberProperty(properties, SDL_PROP_TEXTINPUT_TYPE_NUMBER, digitsOnly ? SDL_TEXTINPUT_TYPE_NUMBER : SDL_TEXTINPUT_TYPE_TEXT);
            SDL_SetNumberProperty(properties, SDL_PROP_TEXTINPUT_CAPITALIZATION_NUMBER, SDL_CAPITALIZE_NONE);
            SDL_SetBooleanProperty(properties, SDL_PROP_TEXTINPUT_AUTOCORRECT_BOOLEAN, false);
            SDL_SetBooleanProperty(properties, SDL_PROP_TEXTINPUT_MULTILINE_BOOLEAN, false);
            const bool started = SDL_StartTextInputWithProperties(window, properties);
            SDL_DestroyProperties(properties);
            return started;
        }

#ifdef __EMSCRIPTEN__
        // clang-format off
        bool IsPrimaryPointerCoarse() {
            return EM_ASM_INT({ return window.matchMedia && window.matchMedia('(pointer: coarse)').matches ? 1 : 0; }) != 0;
        }
        // clang-format on
#endif

#ifdef SDL_PLATFORM_ANDROID
        /// The static field `keyboardInset` of the activity (BagiActivity): the pixels the on-screen keyboard covers, 0 for an activity without it.
        /// The class and the field are looked up once, so a read allocates nothing
        int AndroidKeyboardInsetPixels() {
            static jclass activityClass = nullptr;
            static jfieldID field = nullptr;
            static bool lookedUp = false;
            auto* const env = static_cast<JNIEnv*>(SDL_GetAndroidJNIEnv());
            if (env == nullptr) {
                return 0;
            }
            if (!lookedUp) {
                const auto activity = static_cast<jobject>(SDL_GetAndroidActivity());
                if (activity == nullptr) {
                    return 0;
                }
                const jclass local = env->GetObjectClass(activity);
                field = env->GetStaticFieldID(local, "keyboardInset", "I");
                if (field == nullptr) {
                    env->ExceptionClear();  // NoSuchFieldError: an app with an activity of its own
                } else {
                    activityClass = static_cast<jclass>(env->NewGlobalRef(local));
                }
                env->DeleteLocalRef(local);
                env->DeleteLocalRef(activity);
                lookedUp = true;
            }
            return field != nullptr ? env->GetStaticIntField(activityClass, field) : 0;
        }
#endif

    }  // namespace

    SDLMainWindow::SDLMainWindow() = default;
    SDLMainWindow::~SDLMainWindow() {
#ifdef __EMSCRIPTEN__
        // Destroying the window removes the page handlers that point at _webCanvas; Destroy() is safe to run twice
        Destroy();
#endif
    }

    bool SDLMainWindow::Initialize(StringView configPath) {
        BE_PROFILE_SCOPE("SDLMainWindow::Initialize");

        // The video driver is read by SDL_Init, so the hint has to come first
        if (_headless) {
            SDL_SetHint(SDL_HINT_VIDEO_DRIVER, kHeadlessVideoDriver);
        }
        // Cocoa activates the process and gives it a Dock icon inside SDL_Init, which pulls the owner out of a full-screen Space even
        // when the window is hidden; the background policy has to be chosen before that. Other platforms ignore the hint.
        if (IsHidden()) {
            SDL_SetHint(SDL_HINT_MAC_BACKGROUND_APP, kHintEnabled);
            // SDL_Init forbids the display to sleep, and nobody looks at this window
            SDL_SetHint(SDL_HINT_VIDEO_ALLOW_SCREENSAVER, kHintEnabled);
        }

        if (!SDL_Init(SDL_INIT_VIDEO)) {
            LOG_ERROR("[SDLMainWindow] cannot start the video system: {}", SDL_GetError());
            SDL_ResetHint(SDL_HINT_VIDEO_DRIVER);
            SDL_ResetHint(SDL_HINT_MAC_BACKGROUND_APP);
            SDL_ResetHint(SDL_HINT_VIDEO_ALLOW_SCREENSAVER);
            return false;
        }

        bool initialized = false;
        ScopeGuard guard([&]() {
            if (!initialized) {
                SDL_Quit();
                SDL_ResetHint(SDL_HINT_VIDEO_DRIVER);
                SDL_ResetHint(SDL_HINT_MAC_BACKGROUND_APP);
                SDL_ResetHint(SDL_HINT_VIDEO_ALLOW_SCREENSAVER);
            }
        });

        auto opened = OpenDeserializer(configPath, ConfigManager::IsStrictLayout());
        if (!opened) {
            LOG_ERROR("[SDLMainWindow] {}", opened.error());
            return false;
        }
        IDeserializer& deserializer = **opened;
        deserializer.SetDiagnostics(ConfigManager::GetDiagnostics());

        SDLWindowConfig windowConfig;
        if (!deserializer.BeginObject("window")) {
            LOG_ERROR("[SDLMainWindow] '{}' has no <window> element", configPath);
            return false;
        }
        windowConfig.Deserialize(deserializer);
        deserializer.EndObject();
        deserializer.FinishLoad();
        LogDeserializeErrors(configPath, deserializer);

        SDL_WindowFlags flags = 0;
        if (!windowConfig._windowFlags.empty()) {
            flags = SDLUtils::ParseWindowFlags(StringView(windowConfig._windowFlags));
        }
        // A headless window loses SDL_WINDOW_VULKAN: the dummy driver has no Vulkan surface, the software renderer draws instead
        flags = SDLUtils::ApplyStartOptions(flags, {.headless = _headless, .hidden = IsHidden(), .backend = _backend});
#ifdef __EMSCRIPTEN__
        // Both browser renderers draw with GL. SDL's GLES2 one recreates a window that lacks SDL_WINDOW_OPENGL, and the recreation unregisters
        // every page handler of resize, fullscreenchange and orientationchange (Emscripten removes them by type, not by owner),
        // WebCanvas::Install's too, and the canvas would stop following the page in fullscreen and on rotation
        flags = (flags & ~SDL_WINDOW_VULKAN) | SDL_WINDOW_OPENGL;
#endif

        // The first title; Application sets the composed one once the game is known. A page filled from a pack has a title of its own
        // (tools/export/web), which any title of the window would replace in the tab: SDL writes none for an empty one
        const String firstTitle = IsProjectFromPagePack() ? String() : ComposeWindowTitle(windowConfig._title, {}, false);
        // The dummy driver has no density, so its window is as big as the output in pixels
        _simulation = WindowSimulation{.width = windowConfig._width, .height = windowConfig._height};
        if (_headless && (_startSize || _startDensity)) {
            if (_startSize) {
                _simulation.width = _startSize->width;
                _simulation.height = _startSize->height;
            }
            _simulation.density = _startDensity.value_or(1.0f);
            if (const auto valid = ValidateWindowSimulation(_simulation); !valid) {
                LOG_ERROR("[SDLMainWindow] the start size of the headless window: {}", valid.error());
                _simulation = WindowSimulation{};
                return false;
            }
        }
        const int createWidth = _headless ? SimulatedOutputPixels(_simulation.width, _simulation.density) : windowConfig._width;
        const int createHeight = _headless ? SimulatedOutputPixels(_simulation.height, _simulation.density) : windowConfig._height;
        _window = SDL_CreateWindow(firstTitle.c_str(), createWidth, createHeight, flags);
        if (!_window && (flags & SDL_WINDOW_VULKAN) != 0 && _backend != RenderBackendChoice::Vulkan) {
            // A machine without a Vulkan driver cannot make such a window; the renderer of the config may not need one, and a Vulkan
            // renderer that finds no flag refuses the window, so the fallback renderer takes over. An explicit --backend=vulkan is not retried
            LOG_WARNING("[SDLMainWindow] cannot create the window with SDL_WINDOW_VULKAN, trying without it: {}", SDL_GetError());
            _window = SDL_CreateWindow(firstTitle.c_str(), createWidth, createHeight, flags & ~SDL_WINDOW_VULKAN);
        }
        if (!_window) {
            LOG_ERROR("[SDLMainWindow] cannot create the window: {}", SDL_GetError());  // before the guard quits SDL, which clears the error
            return false;
        }

        if (IsHidden()) {
            // A window the OS considers hidden gets its drawables at the refresh rate of the display (Metal, MoltenVK), whatever the present
            // mode: a shown window that no display covers is composited like any other but never seen, and its present is not paced
            SDL_SetWindowPosition(_window, kOffscreenPosition, kOffscreenPosition);
            SDL_ShowWindow(_window);
        }

        _width = _simulation.width;
        _height = _simulation.height;
        _configuredTitle = windowConfig._title;

#ifdef __EMSCRIPTEN__
        // The canvas fills the browser window: the size of the config is only the start size
        _webCanvas.Install(_window);
#endif

        Subscribe<ApplicationEvents::ApplicationCleanUpEvent, &SDLMainWindow::Destroy>(this);

        initialized = true;
        return true;
    }

    void SDLMainWindow::Destroy() {
        if (_window != nullptr) {
            SDL_DestroyWindow(_window);
            _window = nullptr;
        }
        SDL_Quit();
        SDL_ResetHint(SDL_HINT_VIDEO_DRIVER);  // the next window picks its driver and its app policy again
        SDL_ResetHint(SDL_HINT_MAC_BACKGROUND_APP);
        SDL_ResetHint(SDL_HINT_VIDEO_ALLOW_SCREENSAVER);
        _width = 0;
        _height = 0;
        _simulation = WindowSimulation{};
        _configuredTitle.clear();
    }

    bool SDLMainWindow::IsValid() const {
        return _window != nullptr;
    }

    int SDLMainWindow::GetWidth() const {
        if (IsSimulated()) {
            return _simulation.width;
        }
        // The live size in window units (the window is resizable and starts maximized), the config's while SDL cannot tell
        int width = 0;
        if (_window != nullptr && SDL_GetWindowSize(_window, &width, nullptr) && width > 0) {
            return width;
        }
        return _width;
    }

    int SDLMainWindow::GetHeight() const {
        if (IsSimulated()) {
            return _simulation.height;
        }
        int height = 0;
        if (_window != nullptr && SDL_GetWindowSize(_window, nullptr, &height) && height > 0) {
            return height;
        }
        return _height;
    }

    uint32_t SDLMainWindow::GetWindowId() const {
        return _window != nullptr ? SDL_GetWindowID(_window) : 0;
    }

    float SDLMainWindow::GetPixelDensity() const {
        if (IsSimulated()) {
            return _simulation.density;
        }
        // 0 is SDL's answer for "failed" (and for no window)
        const float density = _window != nullptr ? SDL_GetWindowPixelDensity(_window) : 0.0f;
        return density > 0.0f ? density : IMainWindow::GetPixelDensity();
    }

    float SDLMainWindow::GetDisplayScale() const {
        const float scale = _window != nullptr ? SDL_GetWindowDisplayScale(_window) : 0.0f;
        return scale > 0.0f ? scale : IMainWindow::GetDisplayScale();
    }

    void SDLMainWindow::SetTitle(StringView title) {
        if (_window == nullptr || IsProjectFromPagePack()) {
            return;
        }
        const String text(title.data(), title.size());  // SDL wants a terminated string
        SDL_SetWindowTitle(_window, text.c_str());
    }

    void SDLMainWindow::StartTextInput(const TextInputRequest& request) {
        if (_window == nullptr) {
            return;
        }
        // The kind of keyboard is chosen when text input starts
        if (SDL_TextInputActive(_window) && request.digitsOnly != _textInputDigits) {
            SDL_StopTextInput(_window);
        }
        // Before the start: Android places its keyboard by the area it finds then
        const SDL_Rect area = CoveringRect(request.area);
        SDL_SetTextInputArea(_window, &area, 0);
#ifdef __EMSCRIPTEN__
        StartWebTextInput(request);
#endif
        if (SDL_TextInputActive(_window)) {
            return;
        }
        _textInputDigits = request.digitsOnly;
        if (!StartPlainTextInput(_window, request.digitsOnly)) {
            LOG_WARNING("[SDLMainWindow] cannot start text input: {}", SDL_GetError());
        }
    }

    void SDLMainWindow::StopTextInput() {
        if (_window != nullptr) {
            SDL_StopTextInput(_window);
        }
#ifdef __EMSCRIPTEN__
        StopWebTextInput();
#endif
    }

    bool SDLMainWindow::IsTextInputActive() const {
        return _window != nullptr && SDL_TextInputActive(_window);
    }

    bool SDLMainWindow::IsTouchDevice() const {
#if defined(SDL_PLATFORM_ANDROID) || defined(SDL_PLATFORM_IOS)
        return true;
#elif defined(__EMSCRIPTEN__)
        static const bool coarse = IsPrimaryPointerCoarse();  // asked once: a canvas asks at every draw
        return coarse;
#else
        return false;
#endif
    }

    float SDLMainWindow::GetKeyboardInset() const {
#ifdef __EMSCRIPTEN__
        return WebKeyboardInsetUnits(static_cast<float>(GetWidth()));
#elif defined(SDL_PLATFORM_ANDROID)
        return static_cast<float>(AndroidKeyboardInsetPixels()) / GetPixelDensity();
#else
        return 0.0f;
#endif
    }

    std::expected<void, String> SDLMainWindow::Simulate(const WindowSimulation& simulation) {
        if (!_headless) {
            return std::unexpected(String("this window is a real window, only a headless window can be simulated"));
        }
        if (_window == nullptr) {
            return std::unexpected(String("the window does not exist"));
        }

        const Rect previousSafeArea = GetSafeArea();
        const int pixelWidth = SimulatedOutputPixels(simulation.width, simulation.density);
        const int pixelHeight = SimulatedOutputPixels(simulation.height, simulation.density);
        if (!SDL_SetWindowSize(_window, pixelWidth, pixelHeight)) {
            return std::unexpected(Format("SDL cannot resize the window to {}x{} pixels: {}", pixelWidth, pixelHeight, SDL_GetError()));
        }
        // The dummy driver applies the size at once; the sync makes sure of it for a driver that does not, so the renderer asked next sees the new output
        SDL_SyncWindow(_window);

        _simulation = simulation;
        if (!IsSameRect(GetSafeArea(), previousSafeArea)) {
            SDLEvents::SafeAreaChangedEvent::Emit();
        }
        return {};
    }

    Rect SDLMainWindow::GetSafeArea() const {
#ifdef __EMSCRIPTEN__
        // SDL's driver answers the whole window; the insets of the page (a notch, the system bars) are the web's own
        if (_window != nullptr) {
            const WebSafeArea page = _webCanvas.GetSafeArea(GetWidth(), GetHeight());
            return Rect(static_cast<float>(page.x), static_cast<float>(page.y), static_cast<float>(page.width), static_cast<float>(page.height));
        }
#endif
        if (IsSimulated()) {
            return SimulatedSafeRect(_simulation);
        }
        SDL_Rect area{};
        if (_window == nullptr || !SDL_GetWindowSafeArea(_window, &area) || area.w <= 0 || area.h <= 0) {
            return IMainWindow::GetSafeArea();
        }
        return Rect(static_cast<float>(area.x), static_cast<float>(area.y), static_cast<float>(area.w), static_cast<float>(area.h));
    }

}  // namespace BECore
