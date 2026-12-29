#include "FontLoader.h"

#include <BECore/File/File.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Text/Font.h>
#include <Generated/FontLoader.gen.hpp>

namespace BECore {

    FontLoader::FontLoader() : BackgroundResourceLoader(BE_TASK_LABEL("Load font")) {}

    bool FontLoader::CanLoad(StringView extension) const {
        return extension == ".ttf" || extension == ".otf";
    }

    IntrusivePtr<IResource> FontLoader::Load(PoolString path) {
        BE_PROFILE_SCOPE("FontLoader::Load");
        const auto realPath = CoreManager::GetFileSystem().ResolveContentPath(path.ToStringView());
        if (realPath.Empty()) {
            LOG_ERROR("FontLoader: cannot open '{}'", path.ToStringView());
            return Font::CreateFromMemory(path, {});
        }
        auto bytes = ReadFileBytes(realPath);
        if (!bytes) {
            LOG_ERROR("FontLoader: cannot read '{}': {}", path.ToStringView(), bytes.error());
            return Font::CreateFromMemory(path, {});
        }

        if (bytes->empty()) {
            LOG_ERROR("FontLoader: '{}' is empty", path.ToStringView());
        }

        // Font says why it refuses a file
        auto font = Font::CreateFromMemory(path, std::move(*bytes));
        if (font->GetState() == ResourceState::Loaded) {
            LOG_INFO("FontLoader: loaded font '{}'", path.ToStringView());
        }
        return font;
    }

}  // namespace BECore
