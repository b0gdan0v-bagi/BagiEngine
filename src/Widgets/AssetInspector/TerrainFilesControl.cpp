#include "TerrainFilesControl.h"

#include <BECore/Control/ControlCall.h>
#include <BECore/Control/ControlParams.h>
#include <BECore/Control/ControlService.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/Terrain/TerrainMath.h>
#include <EASTL/algorithm.h>
#include <Generated/TerrainFilesControl.gen.hpp>
#include <Widgets/AssetInspector/AssetFilesControl.h>
#include <Widgets/AssetInspector/AssetInspectorControl.h>
#include <Widgets/AssetInspector/AssetInspectorWidget.h>
#include <Widgets/AssetInspector/TerrainFileEdits.h>

namespace BECore {

    namespace {

        constexpr StringView kEditMethod = "terrain_edit";
        constexpr StringView kPaintMethod = "terrain_paint";

        constexpr StringView kPathKey = "path";
        constexpr StringView kHeightMapKey = "heightMap";
        constexpr StringView kTileSizeKey = "tileSize";
        constexpr StringView kMinHeightKey = "minHeight";
        constexpr StringView kMaxHeightKey = "maxHeight";
        constexpr StringView kOpsKey = "ops";
        constexpr StringView kUndoKey = "undo";
        constexpr StringView kRulesKey = "rules";
        constexpr StringView kResolutionKey = "resolution";
        constexpr StringView kReplaceKey = "replace";
        /// The member that says which operation or rule an object is
        constexpr StringView kOpKey = "op";
        constexpr StringView kWhereKey = "where";
        constexpr StringView kLayerKey = "layer";
        constexpr StringView kSeedKey = "seed";
        constexpr StringView kPointsKey = "points";

        constexpr StringView kInvalidParams = ControlErrors::kInvalidParams;

        [[nodiscard]] StringView ErrorCodeOf(TerrainFileCode code) {
            switch (code) {
                case TerrainFileCode::InvalidParams:
                    return kInvalidParams;
                case TerrainFileCode::AssetNotFound:
                    return AssetInspectorControlErrors::kAssetNotFound;
                case TerrainFileCode::UnsupportedAsset:
                    return AssetFilesControlErrors::kUnsupportedAsset;
                case TerrainFileCode::AssetExists:
                    return AssetFilesControlErrors::kAssetExists;
                case TerrainFileCode::NothingToUndo:
                    return TerrainFilesControlErrors::kNothingToUndo;
                case TerrainFileCode::FileChanged:
                    return TerrainFilesControlErrors::kFileChanged;
                case TerrainFileCode::SaveFailed:
                    break;
            }
            return TerrainFilesControlErrors::kSaveFailed;
        }

        /// The member @p key of @p params when it is there and no null
        [[nodiscard]] Optional<JsonView> FindMember(JsonView params, StringView key) {
            const Optional<JsonView> found = FindParam(params, key);
            return found && !found->IsNull() ? found : Optional<JsonView>();
        }

        /// A number that may be left out. One beyond kMaxTerrainExtent is refused here, so that no narrowing to float loses it
        [[nodiscard]] Optional<ControlError> ReadNumber(JsonView object, StringView place, StringView key, float& target) {
            if (const Optional<JsonView> found = FindMember(object, key)) {
                const Optional<double> value = found->AsDouble();
                if (!value || !(std::abs(*value) <= kMaxTerrainExtent)) {
                    return MakeControlError(kInvalidParams, Format("{}'{}' must be a number within {} of 0", place, key, kMaxTerrainExtent));
                }
                target = static_cast<float>(*value);
            }
            return std::nullopt;
        }

        [[nodiscard]] Optional<ControlError> ReadUint(JsonView object, StringView place, StringView key, uint32_t& target) {
            if (const Optional<JsonView> found = FindMember(object, key)) {
                const Optional<int64_t> value = found->AsInt64();
                if (!value || *value < 0 || *value > int64_t{std::numeric_limits<uint32_t>::max()}) {
                    return MakeControlError(kInvalidParams, Format("{}'{}' must be an integer of 0 or more", place, key));
                }
                target = static_cast<uint32_t>(*value);
            }
            return std::nullopt;
        }

        [[nodiscard]] Optional<ControlError> ReadBool(JsonView params, StringView key, bool& target) {
            if (const Optional<JsonView> found = FindMember(params, key)) {
                const Optional<bool> value = found->AsBool();
                if (!value) {
                    return MakeControlError(kInvalidParams, Format("'{}' must be a boolean", key));
                }
                target = *value;
            }
            return std::nullopt;
        }

        /// The `points` of a road, objects of x, y and z; @p total is what the roads of the call have left
        [[nodiscard]] Optional<ControlError> ReadPoints(JsonView object, StringView place, Vector<Vec3>& points, size_t& total) {
            const Optional<JsonView> found = FindMember(object, kPointsKey);
            if (!found || !found->IsArray()) {
                return MakeControlError(kInvalidParams, Format("{}'{}' must be a list of {{x, y, z}}", place, kPointsKey));
            }
            if (found->Size() > total) {
                return MakeControlError(kInvalidParams, Format("{}the roads of a call have at most {} points together", place, kMaxTerrainRequestRoadPoints));
            }
            total -= found->Size();
            points.reserve(found->Size());
            constexpr StringView names[] = {"x", "y", "z"};
            for (const JsonView item : found->Items()) {
                if (!item.IsObject()) {
                    return MakeControlError(kInvalidParams, Format("{}'{}' must be a list of {{x, y, z}}", place, kPointsKey));
                }
                if (const Optional<ControlError> refused = CheckParamNames(item, kPointsKey, names)) {
                    return refused;
                }
                Vec3 point;
                float* const targets[] = {&point.x, &point.y, &point.z};
                for (size_t i = 0; i < eastl::size(names); ++i) {
                    if (const Optional<ControlError> refused = ReadNumber(item, place, names[i], *targets[i])) {
                        return refused;
                    }
                }
                points.push_back(point);
            }
            return std::nullopt;
        }

        struct NumberMember {
            StringView key;
            float* target = nullptr;
        };

        /// The numbers of one object of `ops` or `rules` into their targets, a member left out keeping its default; a member that is none of them or of @p others is refused
        [[nodiscard]] Optional<ControlError> ReadShape(JsonView object, StringView place, StringView what, Span<const NumberMember> numbers, Span<const StringView> others) {
            Vector<StringView> names(others.begin(), others.end());
            for (const NumberMember& number : numbers) {
                names.push_back(number.key);
            }
            if (const Optional<ControlError> refused = CheckParamNames(object, what, {names.data(), names.size()})) {
                return MakeControlError(kInvalidParams, Format("{}{}", place, refused->message));
            }
            for (const NumberMember& number : numbers) {
                if (const Optional<ControlError> refused = ReadNumber(object, place, number.key, *number.target)) {
                    return refused;
                }
            }
            return std::nullopt;
        }

        [[nodiscard]] Optional<ControlError> ReadOperation(JsonView item, StringView place, TerrainShape& shape, size_t& roadPoints) {
            const Optional<String> op = GetParamString(item, kOpKey);
            const String kind = op.value_or(String());
            constexpr StringView plain[] = {kOpKey};
            if (kind == "level") {
                TerrainLevel level;
                const NumberMember numbers[] = {{"height", &level.height}};
                const Optional<ControlError> refused = ReadShape(item, place, "level", numbers, plain);
                shape = level;
                return refused;
            }
            if (kind == "noise") {
                TerrainNoise noise;
                const NumberMember numbers[] = {{"amplitude", &noise.amplitude}, {"wavelength", &noise.wavelength}, {"offsetX", &noise.offsetX}, {"offsetZ", &noise.offsetZ}};
                constexpr StringView others[] = {kOpKey, kSeedKey};
                Optional<ControlError> refused = ReadShape(item, place, "noise", numbers, others);
                if (!refused) {
                    refused = ReadUint(item, place, kSeedKey, noise.seed);
                }
                shape = noise;
                return refused;
            }
            if (kind == "hill") {
                TerrainHill hill;
                const NumberMember numbers[] = {{"x", &hill.x}, {"z", &hill.z}, {"radius", &hill.radius}, {"height", &hill.height}};
                const Optional<ControlError> refused = ReadShape(item, place, "hill", numbers, plain);
                shape = hill;
                return refused;
            }
            if (kind == "flat") {
                TerrainFlat flat;
                const NumberMember numbers[] = {{"x", &flat.x}, {"z", &flat.z}, {"radius", &flat.radius}, {"blend", &flat.blend}, {"height", &flat.height}};
                const Optional<ControlError> refused = ReadShape(item, place, "flat", numbers, plain);
                shape = flat;
                return refused;
            }
            if (kind == "road") {
                TerrainStrip road;
                const NumberMember numbers[] = {{"width", &road.width}, {"depth", &road.depth}, {"shoulder", &road.shoulder}};
                constexpr StringView others[] = {kOpKey, kPointsKey};
                Optional<ControlError> refused = ReadShape(item, place, "road", numbers, others);
                if (!refused) {
                    refused = ReadPoints(item, place, road.points, roadPoints);
                }
                shape = std::move(road);
                return refused;
            }
            return MakeControlError(kInvalidParams, Format("{}'{}' is one of level, noise, hill, flat, road", place, kOpKey));
        }

        [[nodiscard]] Optional<ControlError> ReadRule(JsonView item, StringView place, TerrainPaintRule& rule, size_t& roadPoints) {
            const Optional<String> where = GetParamString(item, kWhereKey);
            const String kind = where.value_or(String());
            if (!FindMember(item, kLayerKey)) {
                return MakeControlError(kInvalidParams, Format("{}'{}' is required", place, kLayerKey));
            }
            if (const Optional<ControlError> refused = ReadUint(item, place, kLayerKey, rule.layer)) {
                return refused;
            }
            constexpr StringView plain[] = {kWhereKey, kLayerKey};
            if (kind == "fill") {
                rule.where = TerrainFill{};
                return ReadShape(item, place, "fill", {}, plain);
            }
            if (kind == "slope") {
                TerrainSlopeBand slope;
                const NumberMember numbers[] = {{"from", &slope.from}, {"to", &slope.to}};
                const Optional<ControlError> refused = ReadShape(item, place, "slope", numbers, plain);
                rule.where = slope;
                return refused;
            }
            if (kind == "height") {
                TerrainHeightBand height;
                const NumberMember numbers[] = {{"from", &height.from}, {"to", &height.to}};
                const Optional<ControlError> refused = ReadShape(item, place, "height", numbers, plain);
                rule.where = height;
                return refused;
            }
            if (kind == "circle") {
                TerrainCircle circle;
                const NumberMember numbers[] = {{"x", &circle.x}, {"z", &circle.z}, {"radius", &circle.radius}, {"blend", &circle.blend}};
                const Optional<ControlError> refused = ReadShape(item, place, "circle", numbers, plain);
                rule.where = circle;
                return refused;
            }
            if (kind == "road") {
                TerrainRoadBand road;
                const NumberMember numbers[] = {{"width", &road.width}, {"blend", &road.blend}};
                constexpr StringView others[] = {kWhereKey, kLayerKey, kPointsKey};
                Optional<ControlError> refused = ReadShape(item, place, "road", numbers, others);
                if (!refused) {
                    refused = ReadPoints(item, place, road.points, roadPoints);
                }
                rule.where = std::move(road);
                return refused;
            }
            return MakeControlError(kInvalidParams, Format("{}'{}' is one of fill, slope, height, circle, road", place, kWhereKey));
        }

        /// The list `ops` or `rules` of @p params, each item read by @p read into a `TItem`
        template <typename TItem, typename TRead>
        [[nodiscard]] Optional<ControlError> ReadList(JsonView params, StringView key, StringView one, Vector<TItem>& items, TRead read) {
            const Optional<JsonView> found = FindMember(params, key);
            if (!found || !found->IsArray() || found->Size() == 0 || found->Size() > kMaxTerrainRequestShapes) {
                return MakeControlError(kInvalidParams, Format("'{}' must be a list of 1 to {} objects", key, kMaxTerrainRequestShapes));
            }
            items.reserve(found->Size());
            size_t roadPoints = kMaxTerrainRequestRoadPoints;
            for (const JsonView item : found->Items()) {
                const String place = Format("{} {}: ", one, items.size());
                if (!item.IsObject()) {
                    return MakeControlError(kInvalidParams, Format("{}it must be an object", place));
                }
                if (const Optional<ControlError> refused = read(item, StringView(place), items.emplace_back(), roadPoints)) {
                    return refused;
                }
            }
            return std::nullopt;
        }

        /// `tileSize`, `minHeight` and `maxHeight`, all required: a guessed range gives wrong heights
        [[nodiscard]] Optional<ControlError> ReadTile(JsonView params, TerrainTileRange& tile) {
            const Optional<JsonView> size = FindMember(params, kTileSizeKey);
            if (!size || !size->IsObject() || !FindMember(*size, "x") || !FindMember(*size, "y") || !FindMember(params, kMinHeightKey) || !FindMember(params, kMaxHeightKey)) {
                return MakeControlError(kInvalidParams, Format("'{}' as {{x, y}}, '{}' and '{}' are required: those of the TerrainComponent of the tile", kTileSizeKey, kMinHeightKey, kMaxHeightKey));
            }
            constexpr StringView sides[] = {"x", "y"};
            if (const Optional<ControlError> refused = CheckParamNames(*size, kTileSizeKey, sides)) {
                return refused;
            }
            Optional<ControlError> refused = ReadNumber(*size, "tileSize: ", "x", tile.size.x);
            if (!refused) {
                refused = ReadNumber(*size, "tileSize: ", "y", tile.size.y);
            }
            if (!refused) {
                refused = ReadNumber(params, {}, kMinHeightKey, tile.minHeight);
            }
            if (!refused) {
                refused = ReadNumber(params, {}, kMaxHeightKey, tile.maxHeight);
            }
            return refused;
        }

        void HandleEdit(ControlCall& call, ControlService& service, AssetInspectorWidget& widget) {
            constexpr StringView keys[] = {kPathKey, kTileSizeKey, kMinHeightKey, kMaxHeightKey, kOpsKey, kUndoKey};
            if (const Optional<ControlError> refused = CheckParamNames(call.Params(), kEditMethod, keys)) {
                call.Fail(*refused);
                return;
            }
            const std::expected<String, ControlError> path = RequireParamString(call.Params(), kPathKey);
            if (!path) {
                call.Fail(path.error());
                return;
            }
            bool undo = false;
            if (const Optional<ControlError> refused = ReadBool(call.Params(), kUndoKey, undo)) {
                call.Fail(*refused);
                return;
            }

            const FileSystem& files = widget.GetHost().Files();
            const uint64_t writes = widget.GetTerrainEdits().GetWriteCount();
            std::expected<ShapedTerrain, TerrainFileError> done;
            if (undo) {
                if (FindMember(call.Params(), kOpsKey)) {
                    call.Fail(kInvalidParams, "a call takes 'ops' or 'undo', not both");
                    return;
                }
                done = widget.GetTerrainEdits().Undo(files, *path);
            } else {
                TerrainTileRange tile;
                Vector<TerrainShape> shapes;
                Optional<ControlError> refused = ReadTile(call.Params(), tile);
                if (!refused) {
                    refused = ReadList(call.Params(), kOpsKey, "operation", shapes, ReadOperation);
                }
                if (refused) {
                    call.Fail(*refused);
                    return;
                }
                done = widget.GetTerrainEdits().Shape(files, *path, tile, {shapes.data(), shapes.size()});
            }
            if (!done) {
                call.Fail(ErrorCodeOf(done.error().code), done.error().message);
                return;
            }
            // `PastUndo`: no document's history holds the write
            if (widget.GetTerrainEdits().GetWriteCount() != writes) {
                service.ReportFileTouch(StringView(*path), ControlFileChange::PastUndo);
            }
            widget.AssetFilesChanged();

            TerrainEditAnswer answer;
            answer.clipped = done->clipped;
            answer.highest = done->highest;
            answer.lowest = done->lowest;
            answer.path = TextView(StringView(*path));
            answer.side = done->side;
            call.ReplyObject(answer);
        }

        void HandlePaint(ControlCall& call, ControlService& service, AssetInspectorWidget& widget) {
            constexpr StringView keys[] = {kPathKey, kHeightMapKey, kTileSizeKey, kMinHeightKey, kMaxHeightKey, kRulesKey, kResolutionKey, kReplaceKey};
            if (const Optional<ControlError> refused = CheckParamNames(call.Params(), kPaintMethod, keys)) {
                call.Fail(*refused);
                return;
            }
            TerrainWeightMapRequest request;
            std::expected<String, ControlError> path = RequireParamString(call.Params(), kPathKey);
            std::expected<String, ControlError> heightMap = RequireParamString(call.Params(), kHeightMapKey);
            if (!path || !heightMap) {
                call.Fail(!path ? path.error() : heightMap.error());
                return;
            }
            request.path = std::move(*path);
            request.heightMap = std::move(*heightMap);

            Optional<ControlError> refused = ReadTile(call.Params(), request.tile);
            if (!refused) {
                refused = ReadList(call.Params(), kRulesKey, "rule", request.rules, ReadRule);
            }
            if (!refused) {
                refused = ReadUint(call.Params(), {}, kResolutionKey, request.side);
            }
            if (!refused) {
                refused = ReadBool(call.Params(), kReplaceKey, request.replace);
            }
            if (refused) {
                call.Fail(*refused);
                return;
            }

            const auto evict = [&widget](StringView written) { widget.GetHost().Evict(written); };
            const std::expected<Array<float, kTerrainLayers>, TerrainFileError> shares = PaintWeightMap(widget.GetHost().Files(), request, evict);
            if (!shares) {
                call.Fail(ErrorCodeOf(shares.error().code), shares.error().message);
                return;
            }
            service.ReportFileTouch(StringView(request.path), ControlFileChange::PastUndo);
            widget.AssetFilesChanged();

            TerrainPaintAnswer answer;
            answer.path = TextView(StringView(request.path));
            answer.resolution = request.side;
            answer.shares.assign(shares->begin(), shares->end());
            call.ReplyObject(answer);
        }

    }  // namespace

    void RegisterTerrainFilesControl(ControlService& service, AssetInspectorWidget& widget) {
        service.RegisterHandler(kEditMethod, [&service, &widget](ControlCall& call) { HandleEdit(call, service, widget); });
        service.RegisterHandler(kPaintMethod, [&service, &widget](ControlCall& call) { HandlePaint(call, service, widget); });
        service.DescribeMethod(kEditMethod, {"Reshapes a .r16 height map under assets/ by operations in the tile's metres, or takes the last edit back; loaded tiles follow",
                                             {{"path", "string", true, "The virtual path of a height map, as asset_list gives it"},
                                              {"tileSize", "object", false, "{x, y}: the size of the tile's TerrainComponent; required with ops"},
                                              {"minHeight", "number", false, "That of the TerrainComponent; required with ops"},
                                              {"maxHeight", "number", false, "That of the TerrainComponent; required with ops"},
                                              {"ops", "array", false, "In order: {op: level, noise, hill, flat or road, ...}"},
                                              {"undo", "boolean", false, "true instead of ops: what the file held before the last edit"}}});
        service.DescribeMethod(kPaintMethod, {"Paints the weight map of the Terrain shader from a height map by rules, as a PNG under assets/",
                                              {{"path", "string", true, "The virtual path of the .png to write"},
                                               {"heightMap", "string", true, "The virtual path of the .r16 the rules read"},
                                               {"tileSize", "object", true, "{x, y}: the size of the tile's TerrainComponent"},
                                               {"minHeight", "number", true, "That of the TerrainComponent"},
                                               {"maxHeight", "number", true, "That of the TerrainComponent"},
                                               {"rules", "array", true, "In order, over layer 0: {layer, where: fill, slope, height, circle or road, ...}"},
                                               {"resolution", "integer", false, Format("A power of two from {} to {}, default {}", kMinWeightMapSide, kMaxWeightMapSide, kDefaultWeightMapSide)},
                                               {"replace", "boolean", false, "Paint over a file that is there"}}});
    }

    void UnregisterTerrainFilesControl(ControlService& service) {
        service.UnregisterHandler(kEditMethod);
        service.UnregisterHandler(kPaintMethod);
    }

}  // namespace BECore
