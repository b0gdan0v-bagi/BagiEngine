#include "AssetModelLods.h"

#include <BECore/File/File.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/ProjectFolder.h>
#include <BECore/Utils/AsciiText.h>
#include <Widgets/AssetBrowser/AssetFileOps.h>

namespace BECore {

    namespace {

        constexpr StringView kAssetsRoot = "assets/";
        constexpr StringView kModelExtension = ".glb";

        [[nodiscard]] std::unexpected<AssetModelLodsError> Refuse(AssetModelLodsCode code, String message) {
            return std::unexpected(AssetModelLodsError{code, std::move(message)});
        }

    }  // namespace

    std::expected<AssetModelLodsMade, AssetModelLodsError> MakeAssetModelLods(const FileSystem& fileSystem, StringView path, const ModelLodSettings& settings) {
        if (const auto checked = CheckModelLodSettings(settings); !checked) {
            return Refuse(AssetModelLodsCode::InvalidParams, checked.error());
        }
        if (!path.starts_with(kAssetsRoot)) {
            return Refuse(AssetModelLodsCode::InvalidParams, Format("'{}' is not under assets/: levels are made for models of the app's assets only", path));
        }
        if (AsciiText::ToLowerString(PathExtension(path)) != kModelExtension) {
            return Refuse(AssetModelLodsCode::Unsupported, Format("'{}' is not a .glb: levels are written into a binary glTF", PathFilename(path)));
        }
        if (!IsListedAsset(fileSystem, path)) {
            return Refuse(AssetModelLodsCode::NotFound, Format("There is no file '{}': write the path as asset_list gives it", path));
        }
        const auto target = CheckAssetChange(fileSystem, path);
        if (!target) {
            return Refuse(AssetModelLodsCode::Protected, target.error());
        }
        // Not the import's size limit: levels can put a file over it, and they still have to come off again
        const auto bytes = ReadFileBytes(target->file.View());
        if (!bytes) {
            return Refuse(AssetModelLodsCode::Failed, Format("'{}' could not be read: {}", path, bytes.error()));
        }
        auto made = MakeModelLods({bytes->data(), bytes->size()}, settings);
        if (!made) {
            return Refuse(AssetModelLodsCode::Unsupported, Format("'{}': {}", path, made.error()));
        }
        if (const auto written = WriteFileAtomically(target->file.View(), Span<const uint8_t>{made->bytes.data(), made->bytes.size()}); !written) {
            return Refuse(AssetModelLodsCode::Failed, Format("'{}' could not be written: {}", path, written.error()));
        }
        NoteProjectFileWritten(fileSystem, target->file);
        return AssetModelLodsMade{std::move(made->levels), std::move(made->warnings)};
    }

    bool HasAssetModelLodsMadeElsewhere(const FileSystem& fileSystem, StringView path) {
        const auto target = CheckAssetChange(fileSystem, path);
        if (!target) {
            return false;
        }
        const auto bytes = ReadFileBytes(target->file.View());
        return bytes && HasModelLodsMadeElsewhere({bytes->data(), bytes->size()});
    }

}  // namespace BECore
