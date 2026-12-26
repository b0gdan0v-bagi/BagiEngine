#include "HeightMapModel.h"

#include <BECore/File/File.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/Spatial/SceneSpatialSystem.h>
#include <BECore/Terrain/HeightField.h>
#include <BECore/Terrain/TerrainComponent.h>
#include <CoreSDL/ImageFile.h>
#include <EASTL/algorithm.h>

namespace BECore {

    namespace {

        /// Half the length of the road a new window starts with
        constexpr float kRoadHalfLength = 8.0f;
        constexpr float kPercent = 100.0f;
        constexpr uint8_t kWhite = 255;

        uint16_t SampleAt(Span<const uint8_t> bytes, size_t index) {
            return static_cast<uint16_t>(bytes[index * 2] | (bytes[index * 2 + 1] << 8));
        }

    }  // namespace

    HeightMapModel::HeightMapModel(PoolString path, const FileSystem& files, TerrainFileEdits& edits) : _path(path), _files(files), _edits(edits) {
        _inputs.road.points = {Vec3{-kRoadHalfLength, 0.0f, 0.0f}, Vec3{kRoadHalfLength, 0.0f, 0.0f}};
        const StringView virtualPath = path.ToStringView();
        _inputs.weightMap = Format("{}/{}_weights.png", PathParent(virtualPath), PathStem(PathFilename(virtualPath)));
        TerrainPaintRule& steep = _inputs.rules.emplace_back();
        steep.layer = 1;
        steep.where = TerrainSlopeBand{};
        ReadTileFromScene();
        Read();
    }

    void HeightMapModel::ReadTileFromScene() {
        const SceneManager* const scenes = CoreManager::FindSceneManager();
        const Scene* const scene = scenes != nullptr ? scenes->GetActiveScene() : nullptr;
        if (const SceneSpatialSystem* const system = scene != nullptr ? scene->FindSystem<SceneSpatialSystem>() : nullptr) {
            for (const TerrainComponent* const tile : system->GetTerrains()) {
                if (tile->_heightMap == _path) {
                    _inputs.tile = {tile->_size, tile->_minHeight, tile->_maxHeight};
                    _isTileOfScene = true;
                    return;
                }
            }
        }
        const IntrusivePtr<TerrainComponent> fresh = New<TerrainComponent>();
        _inputs.tile = {fresh->_size, fresh->_minHeight, fresh->_maxHeight};
    }

    void HeightMapModel::Read() {
        ++_revision;
        _problem.clear();
        _picture.clear();
        _pictureSide = 0;
        _side = 0;
        _lowestRaw = 0;
        _highestRaw = 0;

        const std::expected<Vector<uint8_t>, String> bytes = ReadFileBytes(_files.ResolvePath(_path.ToStringView()).View(), kMaxHeightMapBytes);
        if (!bytes) {
            _problem = Format("The file cannot be read: {}", bytes.error());
            return;
        }
        const std::expected<uint32_t, String> side = FindR16Side({bytes->data(), bytes->size()});
        if (!side) {
            _problem = Format("This is not a height map: {}", side.error());
            return;
        }
        _side = *side;
        _lowestRaw = SampleAt({bytes->data(), bytes->size()}, 0);
        _highestRaw = _lowestRaw;
        const size_t count = size_t{_side} * _side;
        for (size_t i = 1; i < count; ++i) {
            const uint16_t sample = SampleAt({bytes->data(), bytes->size()}, i);
            _lowestRaw = eastl::min(_lowestRaw, sample);
            _highestRaw = eastl::max(_highestRaw, sample);
        }
        MakePicture({bytes->data(), bytes->size()});
    }

    void HeightMapModel::MakePicture(Span<const uint8_t> bytes) {
        _pictureSide = eastl::min(_side, kMaxPictureSide);
        _picture.reserve(size_t{_pictureSide} * _pictureSide * kBytesPerPixel);
        const uint32_t range = _highestRaw - _lowestRaw;
        for (uint32_t y = 0; y < _pictureSide; ++y) {
            const size_t row = size_t{y} * (_side - 1) / (_pictureSide - 1);
            for (uint32_t x = 0; x < _pictureSide; ++x) {
                const size_t column = size_t{x} * (_side - 1) / (_pictureSide - 1);
                const uint32_t above = SampleAt(bytes, row * _side + column) - _lowestRaw;
                const uint8_t gray = range == 0 ? 0 : static_cast<uint8_t>(above * kWhite / range);
                _picture.insert(_picture.end(), {gray, gray, gray, kWhite});
            }
        }
    }

    TerrainShape HeightMapModel::MakeShape() const {
        switch (_inputs.operation) {
            case HeightMapOperation::Level:
                return _inputs.level;
            case HeightMapOperation::Noise:
                return _inputs.noise;
            case HeightMapOperation::Hill:
                return _inputs.hill;
            case HeightMapOperation::Flat:
                return _inputs.flat;
            case HeightMapOperation::Road:
                break;
        }
        return _inputs.road;
    }

    bool HeightMapModel::Apply() {
        const TerrainShape shape = MakeShape();
        return Take(_edits.Shape(_files, _path.ToStringView(), _inputs.tile, {&shape, 1}));
    }

    bool HeightMapModel::Undo() {
        return Take(_edits.Undo(_files, _path.ToStringView()));
    }

    bool HeightMapModel::Take(const std::expected<ShapedTerrain, TerrainFileError>& done) {
        if (!done) {
            _shapeNote = {done.error().message, true};
            return false;
        }
        _shapeNote = {Format("Heights from {:.2f} to {:.2f} m", done->lowest, done->highest), false};
        if (done->clipped > 0) {
            _shapeNote.text += Format(", {} samples held at the end of the range", done->clipped);
        }
        Read();
        return true;
    }

    HeightMapPaint HeightMapModel::Paint(bool replace, FunctionRef<void(StringView)> evict) {
        TerrainWeightMapRequest request;
        request.path = _inputs.weightMap;
        request.heightMap = String(_path.ToStringView());
        request.tile = _inputs.tile;
        request.side = _inputs.weightMapSide;
        request.replace = replace;
        request.rules = _inputs.rules;

        const std::expected<Array<float, kTerrainLayers>, TerrainFileError> shares = PaintWeightMap(_files, request, evict);
        if (!shares) {
            if (shares.error().code == TerrainFileCode::AssetExists && !replace) {
                _paintNote = {};
                return HeightMapPaint::Exists;
            }
            _paintNote = {shares.error().message, true};
            return HeightMapPaint::Refused;
        }
        const Array<float, kTerrainLayers>& share = *shares;
        _paintNote = {Format("Painted '{}'. Layers 0 to 3 have {:.0f}, {:.0f}, {:.0f} and {:.0f} %", request.path, share[0] * kPercent, share[1] * kPercent, share[2] * kPercent, share[3] * kPercent),
                      false};
        return HeightMapPaint::Painted;
    }

}  // namespace BECore
