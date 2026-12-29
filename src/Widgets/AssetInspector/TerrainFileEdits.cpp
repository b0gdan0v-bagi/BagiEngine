#include "TerrainFileEdits.h"

#include <BECore/Control/ControlParams.h>
#include <BECore/File/File.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/ProjectFolder.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Terrain/HeightField.h>
#include <BECore/Utils/AsciiText.h>
#include <CoreSDL/SDLScreenshot.h>
#include <Widgets/AssetBrowser/AssetFileOps.h>
#include <Widgets/AssetBrowser/AssetImport.h>
#include <Widgets/AssetBrowser/LoadedTerrains.h>

namespace BECore {

    namespace {

        constexpr StringView kHeightMapExtension = ".r16";
        constexpr StringView kWeightMapExtension = ".png";

        std::unexpected<TerrainFileError> Refuse(TerrainFileCode code, String message) {
            return std::unexpected(TerrainFileError{code, std::move(message)});
        }

        /// The bytes of the listed height map @p path
        std::expected<Vector<uint8_t>, TerrainFileError> ReadHeightMapFile(const FileSystem& files, StringView path) {
            if (!AsciiText::EqualsIgnoreCase(PathExtension(path), kHeightMapExtension)) {
                return Refuse(TerrainFileCode::InvalidParams, Format("'{}' is not a height map: a {} file", ShownClientText(path), kHeightMapExtension));
            }
            if (!IsListedAsset(files, path)) {
                return Refuse(TerrainFileCode::AssetNotFound, Format("There is no height map '{}': write the path as asset_list gives it", ShownClientText(path)));
            }
            std::expected<Vector<uint8_t>, String> bytes = ReadFileBytes(files.ResolvePath(path).View(), kMaxHeightMapBytes);
            if (!bytes) {
                return Refuse(TerrainFileCode::UnsupportedAsset, Format("'{}' cannot be read: {}", ShownClientText(path), bytes.error()));
            }
            if (const std::expected<uint32_t, String> side = FindR16Side({bytes->data(), bytes->size()}); !side) {
                return Refuse(TerrainFileCode::UnsupportedAsset, Format("'{}' is not a height map: {}", ShownClientText(path), side.error()));
            }
            return std::move(*bytes);
        }

        std::expected<void, TerrainFileError> WriteInto(const Path& target, StringView path, const Vector<uint8_t>& bytes) {
            if (const auto written = WriteFileAtomically(target.View(), Span<const uint8_t>(bytes.data(), bytes.size())); !written) {
                return Refuse(TerrainFileCode::SaveFailed, Format("'{}' could not be written: {}", ShownClientText(path), written.error()));
            }
            return {};
        }

        /// The bytes into the top layer, and into the tiles that are drawn and collided from them
        std::expected<void, TerrainFileError> WriteHeightMap(const FileSystem& files, PoolString path, const Vector<uint8_t>& bytes) {
            const std::expected<Path, String> target = FindAssetWriteTarget(files, path.ToStringView());
            if (!target) {
                return Refuse(TerrainFileCode::SaveFailed, target.error());
            }
            if (const auto written = WriteInto(*target, path.ToStringView(), bytes); !written) {
                return written;
            }
            NoteProjectFileWritten(files, *target);
            ReloadLoadedTerrains(path);
            return {};
        }

        /// Where the weight map of @p request lands: a listed file it may replace, else a new name of the content
        std::expected<Path, TerrainFileError> FindWeightMapTarget(const FileSystem& files, const TerrainWeightMapRequest& request) {
            const StringView path = request.path;
            const StringView extension = PathExtension(path);
            if (!AsciiText::EqualsIgnoreCase(extension, kWeightMapExtension)) {
                return Refuse(TerrainFileCode::InvalidParams, Format("The weight map '{}' is a {} file", ShownClientText(path), kWeightMapExtension));
            }
            if (IsListedAsset(files, path)) {
                if (!request.replace) {
                    return Refuse(TerrainFileCode::AssetExists, Format("'{}' is there already: pass replace to paint over it", ShownClientText(path)));
                }
                std::expected<Path, String> target = FindAssetWriteTarget(files, path);
                if (!target) {
                    return Refuse(TerrainFileCode::SaveFailed, std::move(target.error()));
                }
                return std::move(*target);
            }

            std::expected<AssetNames, AssetImportError> names = CheckAssetNames(AssetKind::Texture, PathParent(path), PathStem(PathFilename(path)), extension, {}, nullptr);
            if (!names) {
                return Refuse(TerrainFileCode::InvalidParams, std::move(names.error().message));
            }
            std::expected<AssetImportPlan, AssetImportError> plan = PlaceAsset(files, std::move(*names), nullptr);
            if (!plan) {
                const TerrainFileCode code = plan.error().code == AssetImportCode::AssetExists ? TerrainFileCode::AssetExists : TerrainFileCode::SaveFailed;
                return Refuse(code, std::move(plan.error().message));
            }
            // A paint answers and evicts the path it was asked for, so it writes no other one
            if (StringView(plan->path) != path && AsciiText::EqualsIgnoreCase(plan->path, path)) {
                return Refuse(TerrainFileCode::InvalidParams, Format("The content has '{}' as '{}': write that spelling", ShownClientText(path), plan->path));
            }
            if (StringView(plan->path) != path) {
                return Refuse(TerrainFileCode::InvalidParams, Format("The weight map '{}' is not a virtual path such as assets/terrain/weights.png", ShownClientText(path)));
            }
            return std::move(plan->target);
        }

    }  // namespace

    TerrainFileEdits::History& TerrainFileEdits::FindOrAddHistory(PoolString path) {
        for (History& history : _histories) {
            if (history.path == path) {
                return history;
            }
        }
        History& added = _histories.emplace_back();
        added.path = path;
        return added;
    }

    std::expected<ShapedTerrain, TerrainFileError> TerrainFileEdits::Shape(const FileSystem& files, StringView path, const TerrainTileRange& tile, Span<const TerrainShape> shapes) {
        std::expected<Vector<uint8_t>, TerrainFileError> current = ReadHeightMapFile(files, path);
        if (!current) {
            return std::unexpected(std::move(current.error()));
        }
        std::expected<ShapedTerrain, String> shaped = ShapeTerrain({current->data(), current->size()}, tile.size, tile.minHeight, tile.maxHeight, shapes);
        if (!shaped) {
            return Refuse(TerrainFileCode::InvalidParams, std::move(shaped.error()));
        }
        if (shaped->bytes == *current) {
            return std::move(*shaped);
        }

        const PoolString name = PoolString::Intern(path);
        if (const auto written = WriteHeightMap(files, name, shaped->bytes); !written) {
            return std::unexpected(written.error());
        }
        ++_writeCount;
        History& history = FindOrAddHistory(name);
        // The steps below a change of somebody else would take that change back too
        if (history.written != *current) {
            history.steps.clear();
        }
        if (history.steps.size() == kMaxUndoSteps) {
            history.steps.erase(history.steps.begin());
        }
        history.steps.push_back({std::move(*current), tile});
        history.written = shaped->bytes;
        return std::move(*shaped);
    }

    std::expected<ShapedTerrain, TerrainFileError> TerrainFileEdits::Undo(const FileSystem& files, StringView path) {
        const std::expected<Vector<uint8_t>, TerrainFileError> current = ReadHeightMapFile(files, path);
        if (!current) {
            return std::unexpected(current.error());
        }
        const PoolString name = PoolString::Intern(path);
        History& history = FindOrAddHistory(name);
        if (history.steps.empty()) {
            return Refuse(TerrainFileCode::NothingToUndo, Format("There is no edit of '{}' to take back", ShownClientText(path)));
        }
        if (history.written != *current) {
            return Refuse(TerrainFileCode::FileChanged, Format("'{}' was written by somebody else since the last edit: an undo would lose that", ShownClientText(path)));
        }

        const Step& step = history.steps.back();
        // No operation: only what the restored file holds
        std::expected<ShapedTerrain, String> restored = ShapeTerrain({step.bytes.data(), step.bytes.size()}, step.tile.size, step.tile.minHeight, step.tile.maxHeight, {});
        if (!restored) {
            return Refuse(TerrainFileCode::UnsupportedAsset, std::move(restored.error()));
        }
        if (const auto written = WriteHeightMap(files, name, step.bytes); !written) {
            return std::unexpected(written.error());
        }
        ++_writeCount;
        history.written = restored->bytes;
        history.steps.pop_back();
        return std::move(*restored);
    }

    std::expected<Array<float, kTerrainLayers>, TerrainFileError> PaintWeightMap(const FileSystem& files, const TerrainWeightMapRequest& request, FunctionRef<void(StringView)> evict) {
        const std::expected<Path, TerrainFileError> target = FindWeightMapTarget(files, request);
        if (!target) {
            return std::unexpected(target.error());
        }
        const std::expected<Vector<uint8_t>, TerrainFileError> bytes = ReadHeightMapFile(files, request.heightMap);
        if (!bytes) {
            return std::unexpected(bytes.error());
        }
        const TerrainTileRange& tile = request.tile;
        if (!(tile.maxHeight > tile.minHeight)) {
            return Refuse(TerrainFileCode::InvalidParams, Format("the heights from {} to {} are not a range: the highest must be above the lowest", tile.minHeight, tile.maxHeight));
        }
        const std::expected<HeightField, String> field = HeightField::FromR16({bytes->data(), bytes->size()}, tile.size, tile.minHeight, tile.maxHeight);
        if (!field) {
            return Refuse(TerrainFileCode::InvalidParams, field.error());
        }
        std::expected<PaintedTerrain, String> painted = PaintTerrain(*field, request.side, {request.rules.data(), request.rules.size()});
        if (!painted) {
            return Refuse(TerrainFileCode::InvalidParams, std::move(painted.error()));
        }
        const std::expected<PngImage, String> png = EncodePng(PixelBuffer{request.side, request.side, std::move(painted->pixels)}, 0);
        if (!png) {
            return Refuse(TerrainFileCode::SaveFailed, Format("The weight map could not be encoded: {}", png.error()));
        }
        if (const auto written = WriteInto(*target, request.path, png->bytes); !written) {
            return std::unexpected(written.error());
        }
        NoteProjectFileWritten(files, *target);
        evict(request.path);
        return painted->shares;
    }

}  // namespace BECore
