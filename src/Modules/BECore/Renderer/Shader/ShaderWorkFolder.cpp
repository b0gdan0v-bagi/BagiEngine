#include "ShaderWorkFolder.h"

#include <BECore/File/File.h>

namespace BECore {

    namespace {

        constexpr StringView kWorkFolderPrefix = "work-";
        constexpr StringView kTempWorkFolder = "BagiEngineShaderWork";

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
        const String folder = String((parent / Format("{}{}", kWorkFolderPrefix, UniqueName())).View());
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
