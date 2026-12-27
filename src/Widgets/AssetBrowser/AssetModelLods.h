#pragma once

#include <BECore/Model/GltfLodWriter.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <cstdint>
#include <expected>

namespace BECore {

    class FileSystem;

    CORE_ENUM(AssetModelLodsCode, uint8_t,
              InvalidParams,  ///< not a path under assets/, or numbers out of their ranges
              NotFound,
              Unsupported,  ///< no .glb, or a model MakeModelLods refuses
              Protected,    ///< not a file of the app's own
              Failed)       ///< the file could not be read or written

    struct AssetModelLodsError {
        AssetModelLodsCode code = AssetModelLodsCode::InvalidParams;
        String message;
    };

    struct AssetModelLodsMade {
        Vector<ModelLevel> levels;  ///< what the file holds now
        Vector<String> warnings;
    };

    /**
     * @brief MakeModelLods over a model of the app, written back in place (`Widgets/AssetInspector/CLAUDE.md`, "Levels of detail of a model")
     *
     * A refusal leaves the file as it was. Whoever holds the loaded model is the caller's to tell.
     */
    [[nodiscard]] std::expected<AssetModelLodsMade, AssetModelLodsError> MakeAssetModelLods(const FileSystem& fileSystem, StringView path, const ModelLodSettings& settings);

    /// HasModelLodsMadeElsewhere() of a model of the app; false for a file that is not the app's to change or cannot be read
    [[nodiscard]] bool HasAssetModelLodsMadeElsewhere(const FileSystem& fileSystem, StringView path);

}  // namespace BECore
