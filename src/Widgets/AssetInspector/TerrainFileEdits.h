#pragma once

#include <BECore/Math/Vec2.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Terrain/TerrainPainting.h>
#include <BECore/Terrain/TerrainShaping.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <BECore/Utils/FunctionRef.h>
#include <cstdint>
#include <expected>

/**
 * The writes of height maps and weight maps into the content (the rules: `.claude/rules/control-editor-api.md`, "terrain_edit, terrain_paint").
 * No ImGui. A refusal is a code and one sentence and leaves the disk as it was.
 */

namespace BECore {

    class FileSystem;

    /// The bytes of the largest `.r16`
    inline constexpr size_t kMaxHeightMapBytes = size_t{kMaxHeightFieldSide} * kMaxHeightFieldSide * sizeof(uint16_t);

    CORE_ENUM(TerrainFileCode, uint8_t, InvalidParams, AssetNotFound, UnsupportedAsset, AssetExists, NothingToUndo, FileChanged, SaveFailed)

    struct TerrainFileError {
        TerrainFileCode code = TerrainFileCode::InvalidParams;
        String message;
    };

    /// What the `TerrainComponent` of a tile says of its height map, which the file itself does not hold
    struct TerrainTileRange {
        Vec2 size;
        float minHeight = 0.0f;
        float maxHeight = 0.0f;
    };

    /**
     * @brief The edits of `.r16` files and their undo, kept in memory for as long as the object lives
     *
     * A path is one the asset listing has, in its letters. A write goes into the top layer of `assets`, and the tiles of the loaded scenes that name
     * the path read it again.
     */
    class TerrainFileEdits {
    public:
        static constexpr size_t kMaxUndoSteps = 16;

        /// ShapeTerrain() of the file at @p path, written back. A call that changes no byte writes nothing and is no undo step
        [[nodiscard]] std::expected<ShapedTerrain, TerrainFileError> Shape(const FileSystem& files, StringView path, const TerrainTileRange& tile, Span<const TerrainShape> shapes);

        /// Writes back what the file at @p path held before the last Shape(); refused when somebody else wrote the file since. Measured in the range of that step
        [[nodiscard]] std::expected<ShapedTerrain, TerrainFileError> Undo(const FileSystem& files, StringView path);

        /// How many times Shape() and Undo() have written a file: unmoved by a call that wrote nothing, which its answer does not tell
        [[nodiscard]] uint64_t GetWriteCount() const {
            return _writeCount;
        }

    private:
        struct Step {
            Vector<uint8_t> bytes;  ///< before the edit
            TerrainTileRange tile;  ///< of the edit
        };

        struct History {
            PoolString path;
            Vector<uint8_t> written;  ///< what the file holds unless somebody else wrote it
            Vector<Step> steps;       ///< the latest last
        };

        [[nodiscard]] History& FindOrAddHistory(PoolString path);

        Vector<History> _histories;
        uint64_t _writeCount = 0;
    };

    struct TerrainWeightMapRequest {
        String path;       ///< of the `.png` under `assets/`
        String heightMap;  ///< of the `.r16` the rules read
        TerrainTileRange tile;
        uint32_t side = kDefaultWeightMapSide;
        bool replace = false;  ///< a file at `path` is written over
        Vector<TerrainPaintRule> rules;
    };

    /// PaintTerrain() over the height map, written as a PNG; the share of each layer. @p evict is called with the path written
    [[nodiscard]] std::expected<Array<float, kTerrainLayers>, TerrainFileError> PaintWeightMap(const FileSystem& files, const TerrainWeightMapRequest& request, FunctionRef<void(StringView)> evict);

}  // namespace BECore
