#pragma once

#include <BECore/Utils/ChildProcess.h>
#include <BECore/Utils/EngineTools.h>
#include <SDL3/SDL.h>

/**
 * What the machine can do, asked of SDL and of the system without the code under test: a case skips when the answer is no, and asserts the
 * engine's own start when it is yes, so a broken start never passes as a machine without the thing
 */
namespace BECore::Tests {

    inline constexpr const char* kNoDummyVideoDriverSkip = "SDL is built without its dummy video driver";
    inline constexpr const char* kNoDummyAudioDriverSkip = "SDL is built without its dummy audio driver";
    inline constexpr const char* kNoSoftwareRenderDriverSkip = "SDL is built without its software renderer";
    inline constexpr const char* kNoEnginePythonSkip = "no Python to run the tools with: neither BAGI_PYTHON nor the default one is found";

    namespace Detail {

        inline bool IsAmongSdlDrivers(StringView wanted, int count, const char* (*nameOf)(int)) {
            for (int index = 0; index < count; ++index) {
                if (StringView(nameOf(index)) == wanted) {
                    return true;
                }
            }
            return false;
        }

    }  // namespace Detail

    inline bool HasDummyVideoDriver() {
        return Detail::IsAmongSdlDrivers("dummy", SDL_GetNumVideoDrivers(), &SDL_GetVideoDriver);
    }

    inline bool HasDummyAudioDriver() {
        return Detail::IsAmongSdlDrivers("dummy", SDL_GetNumAudioDrivers(), &SDL_GetAudioDriver);
    }

    inline bool HasSoftwareRenderDriver() {
        return Detail::IsAmongSdlDrivers("software", SDL_GetNumRenderDrivers(), &SDL_GetRenderDriver);
    }

    /// Why a headless window with the software renderer cannot be made here, else null
    inline const char* HeadlessSoftwareRendererSkip() {
        if (!HasDummyVideoDriver()) {
            return kNoDummyVideoDriverSkip;
        }
        return HasSoftwareRenderDriver() ? nullptr : kNoSoftwareRenderDriverSkip;
    }

    inline bool HasEnginePython() {
        return FindProgram(EnginePython()).has_value();
    }

}  // namespace BECore::Tests
