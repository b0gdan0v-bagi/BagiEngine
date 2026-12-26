#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Terrain/TerrainPainting.h>
#include <BECore/Terrain/TerrainShaping.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <BECore/Utils/FunctionRef.h>
#include <Widgets/AssetInspector/TerrainFileEdits.h>
#include <cstdint>

namespace BECore {

    class FileSystem;

    CORE_ENUM(HeightMapOperation, uint8_t, Level, Noise, Hill, Flat, Road)

    /// What a Paint() did; `Exists`: the file is there, and only a call with `replace` writes over it
    CORE_ENUM(HeightMapPaint, uint8_t, Painted, Exists, Refused)

    /// What the person set in the window of a height map: the parameters of `terrain_edit` and `terrain_paint`
    struct HeightMapInputs {
        TerrainTileRange tile;
        HeightMapOperation operation = HeightMapOperation::Hill;
        TerrainLevel level;
        TerrainNoise noise;
        TerrainHill hill;
        TerrainFlat flat;
        TerrainStrip road;
        String weightMap;  ///< the virtual path of the `.png`
        uint32_t weightMapSide = kDefaultWeightMapSide;
        Vector<TerrainPaintRule> rules;
    };

    /// The line under the buttons: what the last action did or why it did nothing
    struct HeightMapNote {
        String text;
        bool isRefusal = false;
    };

    /**
     * @brief What the window of a `.r16` shows and does, with no ImGui
     *
     * The tile's size and range come from a tile of the active scene that names the file, else from a new `TerrainComponent`; they are read once, so
     * that a change of the file keeps what the person set.
     */
    class HeightMapModel {
    public:
        /// The most pixels a side of GetPicture(); a larger map is thinned
        static constexpr uint32_t kMaxPictureSide = 512;

        /// @p files and @p edits must outlive the model
        HeightMapModel(PoolString path, const FileSystem& files, TerrainFileEdits& edits);

        /// Reads the file again: its side, its range and the picture
        void Read();

        /// The chosen operation on the file, as one `terrain_edit` of it
        bool Apply();

        bool Undo();

        /// The weight map of the rules over the file; @p evict is called with the path written
        HeightMapPaint Paint(bool replace, FunctionRef<void(StringView)> evict);

        [[nodiscard]] HeightMapInputs& GetInputs() {
            return _inputs;
        }

        /// Whether the tile's size and range are those of a tile of the active scene
        [[nodiscard]] bool IsTileOfScene() const {
            return _isTileOfScene;
        }

        /// Why the file is no height map; empty for one that is
        [[nodiscard]] const String& GetProblem() const {
            return _problem;
        }

        /// Samples a side, 0 with a problem
        [[nodiscard]] uint32_t GetSide() const {
            return _side;
        }
        [[nodiscard]] uint16_t GetLowestRaw() const {
            return _lowestRaw;
        }
        [[nodiscard]] uint16_t GetHighestRaw() const {
            return _highestRaw;
        }

        /// RGBA of GetPictureSide() x GetPictureSide() pixels, top row the -Z edge: black is the lowest sample of the file, white the highest
        [[nodiscard]] const Vector<uint8_t>& GetPicture() const {
            return _picture;
        }
        [[nodiscard]] uint32_t GetPictureSide() const {
            return _pictureSide;
        }
        /// Moves with each Read()
        [[nodiscard]] uint32_t GetRevision() const {
            return _revision;
        }

        [[nodiscard]] const HeightMapNote& GetShapeNote() const {
            return _shapeNote;
        }
        [[nodiscard]] const HeightMapNote& GetPaintNote() const {
            return _paintNote;
        }

    private:
        void ReadTileFromScene();
        [[nodiscard]] TerrainShape MakeShape() const;
        bool Take(const std::expected<ShapedTerrain, TerrainFileError>& done);
        void MakePicture(Span<const uint8_t> bytes);

        PoolString _path;
        const FileSystem& _files;
        TerrainFileEdits& _edits;
        HeightMapInputs _inputs;
        HeightMapNote _shapeNote;
        HeightMapNote _paintNote;
        String _problem;
        Vector<uint8_t> _picture;
        uint32_t _pictureSide = 0;
        uint32_t _side = 0;
        uint32_t _revision = 0;
        uint16_t _lowestRaw = 0;
        uint16_t _highestRaw = 0;
        bool _isTileOfScene = false;
    };

}  // namespace BECore
