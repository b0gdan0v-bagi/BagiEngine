#include "SDLUtils.h"

#include <BECore/Reflection/StrictText.h>

namespace BECore {

    SDL_BlendMode SDLUtils::ToSDLBlendMode(BlendMode mode) {
        switch (mode) {
            case BlendMode::Add:
                return SDL_BLENDMODE_ADD;
            case BlendMode::Multiply:
                return SDL_BLENDMODE_MUL;
            case BlendMode::Alpha:
                break;
        }
        return SDL_BLENDMODE_BLEND;
    }

    namespace {
        struct FlagEntry {
            StringView name;
            SDL_WindowFlags value;
        };

        template <size_t N>
        consteval Array<FlagEntry, N> SortFlagEntryFlags(Array<FlagEntry, N> data) {
            std::sort(data.begin(), data.end(), [](const FlagEntry& a, const FlagEntry& b) { return a.name < b.name; });
            return data;
        }

        constexpr auto kFlagTable = SortFlagEntryFlags(Array<FlagEntry, 25>{{
            {.name = "SDL_WINDOW_FULLSCREEN", .value = SDL_WINDOW_FULLSCREEN},
            {.name = "SDL_WINDOW_OPENGL", .value = SDL_WINDOW_OPENGL},
            {.name = "SDL_WINDOW_OCCLUDED", .value = SDL_WINDOW_OCCLUDED},
            {.name = "SDL_WINDOW_HIDDEN", .value = SDL_WINDOW_HIDDEN},
            {.name = "SDL_WINDOW_BORDERLESS", .value = SDL_WINDOW_BORDERLESS},
            {.name = "SDL_WINDOW_RESIZABLE", .value = SDL_WINDOW_RESIZABLE},
            {.name = "SDL_WINDOW_MINIMIZED", .value = SDL_WINDOW_MINIMIZED},
            {.name = "SDL_WINDOW_MAXIMIZED", .value = SDL_WINDOW_MAXIMIZED},
            {.name = "SDL_WINDOW_MOUSE_GRABBED", .value = SDL_WINDOW_MOUSE_GRABBED},
            {.name = "SDL_WINDOW_INPUT_FOCUS", .value = SDL_WINDOW_INPUT_FOCUS},
            {.name = "SDL_WINDOW_MOUSE_FOCUS", .value = SDL_WINDOW_MOUSE_FOCUS},
            {.name = "SDL_WINDOW_EXTERNAL", .value = SDL_WINDOW_EXTERNAL},
            {.name = "SDL_WINDOW_MODAL", .value = SDL_WINDOW_MODAL},
            {.name = "SDL_WINDOW_HIGH_PIXEL_DENSITY", .value = SDL_WINDOW_HIGH_PIXEL_DENSITY},
            {.name = "SDL_WINDOW_MOUSE_CAPTURE", .value = SDL_WINDOW_MOUSE_CAPTURE},
            {.name = "SDL_WINDOW_MOUSE_RELATIVE_MODE", .value = SDL_WINDOW_MOUSE_RELATIVE_MODE},
            {.name = "SDL_WINDOW_ALWAYS_ON_TOP", .value = SDL_WINDOW_ALWAYS_ON_TOP},
            {.name = "SDL_WINDOW_UTILITY", .value = SDL_WINDOW_UTILITY},
            {.name = "SDL_WINDOW_TOOLTIP", .value = SDL_WINDOW_TOOLTIP},
            {.name = "SDL_WINDOW_POPUP_MENU", .value = SDL_WINDOW_POPUP_MENU},
            {.name = "SDL_WINDOW_KEYBOARD_GRABBED", .value = SDL_WINDOW_KEYBOARD_GRABBED},
            {.name = "SDL_WINDOW_VULKAN", .value = SDL_WINDOW_VULKAN},
            {.name = "SDL_WINDOW_METAL", .value = SDL_WINDOW_METAL},
            {.name = "SDL_WINDOW_TRANSPARENT", .value = SDL_WINDOW_TRANSPARENT},
            {.name = "SDL_WINDOW_NOT_FOCUSABLE", .value = SDL_WINDOW_NOT_FOCUSABLE},
        }});
    }  // namespace

    SDL_WindowFlags SDLUtils::ParseWindowFlags(StringView flagsString) {
        SDL_WindowFlags result = 0;
        for (const StringView part : StringUtils::Split(flagsString, '|')) {
            const StringView flagName = StrictText::TrimAsciiSpaces(part);
            if (flagName.empty()) {
                continue;
            }
            const SDL_WindowFlags flagValue = GetWindowFlagValue(flagName);
            if (flagValue == 0) {
                LOG_WARNING("[SDLUtils] unknown window flag '{}' is ignored", flagName);
            }
            result |= flagValue;
        }

        return result;
    }

    Vector<String> SDLUtils::GetWindowFlagNames() {
        Vector<String> names;
        names.reserve(kFlagTable.size());
        for (const FlagEntry& entry : kFlagTable) {
            names.emplace_back(entry.name.data(), entry.name.size());
        }
        return names;
    }

    SDL_WindowFlags SDLUtils::ApplyStartOptions(SDL_WindowFlags flags, const WindowStartOptions& options) {
        if (options.backend == RenderBackendChoice::SdlGpu) {
            flags &= ~SDL_WINDOW_VULKAN;
        } else if (options.backend == RenderBackendChoice::Vulkan) {
            flags |= SDL_WINDOW_VULKAN;
        } else if (options.backend == RenderBackendChoice::SdlGpuApi) {
            // SDL's GPU API draws with Metal on Apple and with Vulkan elsewhere
#if defined(SDL_PLATFORM_APPLE)
            flags &= ~SDL_WINDOW_VULKAN;
#else
            flags |= SDL_WINDOW_VULKAN;
#endif
        }
        if (options.hidden) {
            flags |= SDL_WINDOW_HIDDEN | SDL_WINDOW_BORDERLESS | SDL_WINDOW_NOT_FOCUSABLE | SDL_WINDOW_UTILITY;
            flags &= ~(SDL_WINDOW_MAXIMIZED | SDL_WINDOW_HIGH_PIXEL_DENSITY);
        }
        // SDL applies both when a hidden window is shown, and to the dummy window at once, which changes the output size
        if (options.hidden || options.headless) {
            flags &= ~(SDL_WINDOW_FULLSCREEN | SDL_WINDOW_MINIMIZED);
        }
        if (options.headless) {
            flags &= ~SDL_WINDOW_VULKAN;
        }
        return flags;
    }

    RenderBackendChoice SDLUtils::WindowBackendFor(RenderBackendChoice requested, bool configNamesSdlGpuApi) {
        return requested == RenderBackendChoice::Auto && configNamesSdlGpuApi ? RenderBackendChoice::SdlGpuApi : requested;
    }

    SDL_WindowFlags SDLUtils::GetWindowFlagValue(StringView flagName) {
        auto it = std::ranges::lower_bound(kFlagTable, flagName, {}, &FlagEntry::name);

        if (it != kFlagTable.end() && it->name == flagName) {
            return it->value;
        }

        return 0;
    }
}  // namespace BECore
