#include "ShaderWorkFolder.h"

#include <BECore/File/File.h>
#include <BECore/Renderer/Shader/ShaderCache.h>
#include <SDL3/SDL_platform_defines.h>
#include <SDL3/SDL_stdinc.h>

namespace BECore {

    namespace {

        constexpr StringView kWorkFolderPrefix = "work-";
        constexpr StringView kTempWorkFolder = "BagiEngineShaderWork";

        /// The temp folder of the OS from its environment (the file layer knows none), empty when there is none
        Path SystemTempFolder() {
            for (const char* name : {"TMPDIR", "TEMP", "TMP"}) {
                if (const char* value = SDL_getenv(name); value != nullptr && value[0] != '\0') {
                    return Path(StringView(value));
                }
            }
#if defined(SDL_PLATFORM_WINDOWS)
            return {};
#else
            return Path(StringView("/tmp"));
#endif
        }

    }  // namespace

    ShaderWorkFolder::ShaderWorkFolder(const Path& parent) {
        if (!parent.Empty()) {
            Make(parent);
        }
        if (_folder.empty()) {
            if (const Path temp = SystemTempFolder(); !temp.Empty()) {
                Make(temp / kTempWorkFolder);
            }
        }
    }

    ShaderWorkFolder::~ShaderWorkFolder() {
        Remove();
    }

    ShaderWorkFolder::ShaderWorkFolder(ShaderWorkFolder&& other) noexcept : _folder(std::exchange(other._folder, String())) {}

    ShaderWorkFolder& ShaderWorkFolder::operator=(ShaderWorkFolder&& other) noexcept {
        if (this != &other) {
            Remove();
            _folder = std::exchange(other._folder, String());
        }
        return *this;
    }

    void ShaderWorkFolder::Make(const Path& parent) {
        const String folder = String((parent / Format("{}{}", kWorkFolderPrefix, ShaderCache::UniqueName())).View());
        if (CreateDirectories(folder)) {
            _folder = folder;
        }
    }

    void ShaderWorkFolder::Remove() {
        if (!_folder.empty()) {
            static_cast<void>(RemoveTree(_folder));
            _folder.clear();
        }
    }

}  // namespace BECore
