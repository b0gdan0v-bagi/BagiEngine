#include "TerrainComponent.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Resource/ContentRead.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Scene/ComponentProblems.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/Spatial/SceneSpatialSystem.h>
#include <BECore/Scene/Spatial/SpatialWorld.h>
#include <BECore/Terrain/HeightMapLoader.h>
#include <BECore/Terrain/HeightMapResource.h>
#include <Generated/TerrainComponent.gen.hpp>
#include <cmath>

namespace BECore {

    namespace {

        /// By which the rounding of a node's parents may leave the linear part of its world matrix off the identity
        constexpr float kTurnTolerance = 1e-4f;

        bool IsOnlyMoved(const Mat4& world) {
            for (size_t row = 0; row < 3; ++row) {
                for (size_t column = 0; column < 3; ++column) {
                    if (std::abs(world(row, column) - (row == column ? 1.0f : 0.0f)) > kTurnTolerance) {
                        return false;
                    }
                }
            }
            return true;
        }

        /// Whether a loader takes the name, so that who loads ahead can be told of it
        bool IsHeightMapAsset(PoolString heightMap) {
            return heightMap.ToStringView().ends_with(kHeightMapFileSuffix);
        }

        const TerrainComponent* FindTile(const Scene& scene, float x, float z) {
            const SceneSpatialSystem* const system = scene.FindSystem<SceneSpatialSystem>();
            if (system == nullptr) {
                return nullptr;
            }
            for (const TerrainComponent* tile : system->GetTerrains()) {
                if (tile->IsEnabled() && tile->GetHeightAt(x, z)) {
                    return tile;
                }
            }
            return nullptr;
        }

    }  // namespace

    TerrainComponent::TerrainComponent() = default;
    TerrainComponent::~TerrainComponent() = default;

    void TerrainComponent::OnAttached() {
        UniquePtr<TerrainPreparation> ahead = TakeAhead();
        Refresh();
        LoadMaterial();
        _registration.Attach(GetNode().TryGetScene(), [this, &ahead](SceneSpatialSystem& system) { system.AddTerrain(*this, std::move(ahead), {}); });
    }

    bool TerrainComponent::PrepareAttach(Scene& scene, const SceneNode& /*node*/, const Mat4& world) {
        if (_ahead && !IsCurrent(*_ahead)) {
            _ahead.reset();
        }
        if (!_ahead) {
            // Generated ground stays until another height map is named, also when its size changed
            const bool isGroundKept = IsGroundMade() || (_isGenerated && _heightMap == _inputs.heightMap);
            const IntrusivePtr<const HeightMapResource> heightMap = isGroundKept ? IntrusivePtr<const HeightMapResource>() : FindCachedHeightMap();
            // With nothing to make the ground of, the attach does what there is to do, and says what is missing
            if (!heightMap && !(IsGroundMade() && _heights)) {
                return true;
            }
            _ahead = MakeUnique<Ahead>();
            _ahead->inputs = MakeInputs();
            _ahead->heightMap = heightMap;
            if (!heightMap) {
                _ahead->heights = _heights;
            }
        }
        const auto start = [this](const Optional<TerrainView>& view) {
            if (_ahead->heights) {
                return TerrainChunkBuild::StartTile(_ahead->heights, _chunkCells, view);
            }
            // A copy: a piece given up may drop its height map from the cache while the build runs
            const Span<const uint8_t> bytes = _ahead->heightMap->GetBytes();
            return TerrainChunkBuild::StartGround({{bytes.begin(), bytes.end()}, _size, _minHeight, _maxHeight, _strips}, _chunkCells, view);
        };
        return scene.GetOrMakeSystem<SceneSpatialSystem>().PrepareTerrain(_ahead->ground, {world(0, 3), world(1, 3), world(2, 3)}, _lodDistance, start, {});
    }

    bool TerrainComponent::IsCurrent(const Ahead& ahead) const {
        if (!HasInputs(ahead.inputs)) {
            return false;
        }
        return ahead.heights ? ahead.heights == _heights : !IsGroundMade() && ahead.heightMap == FindCachedHeightMap();
    }

    UniquePtr<TerrainPreparation> TerrainComponent::TakeAhead() {
        const UniquePtr<Ahead> ahead = std::move(_ahead);
        if (!ahead || !ahead->ground || !IsCurrent(*ahead)) {
            return {};
        }
        ahead->ground->TakeMade();
        TerrainGround& ground = ahead->ground->GetGround();
        if (!ground.heights) {
            return {};
        }
        if (!ahead->heights) {
            _samples = std::move(ground.samples);
            _side = ground.side;
            _heights = ground.heights;
            _isGenerated = false;
            _inputs = std::move(ahead->inputs);
            ++_revision;
        }
        return std::move(ahead->ground);
    }

    IntrusivePtr<const TerrainHeights> TerrainComponent::FindHeightsAhead() const {
        if (!_ahead || !_ahead->ground || !IsCurrent(*_ahead)) {
            return {};
        }
        return _ahead->ground->GetGround().heights;
    }

    void TerrainComponent::OnDetached() {
        _registration.Detach([this](SceneSpatialSystem& system) { system.RemoveTerrain(*this, {}); });
    }

    void TerrainComponent::CollectAssets(Vector<PoolString>& assets) const {
        MeshRendererComponent::CollectMaterialAssets(_material, assets);
        if (IsHeightMapAsset(_heightMap)) {
            assets.push_back(_heightMap);
        }
    }

    void TerrainComponent::OnPropertyWritten(StringView /*field*/) {
        // By what the fields hold and not by the name: the inspector gives none
        Refresh();
        LoadMaterial();
    }

    Material TerrainComponent::MakeMaterial() const {
        return MeshRendererComponent::MakeMaterial(_material, _surface);
    }

    void TerrainComponent::LoadMaterial() {
        MeshRendererComponent::Load(_material, _surface, "TerrainComponent");
        // The instances of the last fill borrow a material file that may have just been let go
        if (SceneSpatialSystem* const system = _registration.GetSystem()) {
            system->OnTerrainMaterialChanged({});
        }
    }

    TerrainComponent::Inputs TerrainComponent::MakeInputs() const {
        return {_heightMap, _size, _minHeight, _maxHeight, _chunkCells, _strips};
    }

    bool TerrainComponent::HasInputs(const Inputs& inputs) const {
        return _heightMap == inputs.heightMap && _size == inputs.size && _minHeight == inputs.minHeight && _maxHeight == inputs.maxHeight && _chunkCells == inputs.chunkCells &&
               _strips == inputs.strips;
    }

    void TerrainComponent::Refresh() {
        if (IsGroundMade()) {
            return;
        }
        const Inputs inputs = MakeInputs();
        const bool isNewFile = inputs.heightMap != _inputs.heightMap;
        const bool isFileStale = isNewFile || _samples.empty() || inputs.minHeight != _inputs.minHeight || inputs.maxHeight != _inputs.maxHeight;
        _inputs = inputs;
        if (isNewFile || (!_isGenerated && isFileStale)) {
            _isGenerated = false;
            ReadHeightMap();
        }
        BuildField();
        ++_revision;
    }

    void TerrainComponent::ReadHeightMap() {
        if (_heightMap.Empty()) {
            _samples.clear();
            _side = 0;
            return;
        }
        TakeSamples(TakeHeightMap());
    }

    void TerrainComponent::TakeSamples(const std::expected<HeightField, String>& loaded) {
        _samples.clear();
        _side = 0;
        if (loaded) {
            _samples.assign(loaded->Samples().begin(), loaded->Samples().end());
            _side = loaded->Side();
        } else {
            LOG_ERROR("TerrainComponent: {}", loaded.error());
        }
    }

    void TerrainComponent::ReloadHeightMap() {
        if (_isGenerated || _heightMap.Empty()) {
            return;
        }
        // Not through Refresh(), which reads the file only when a field moved
        _inputs = MakeInputs();
        // The cache may hold the samples from before the rewrite
        TakeSamples(LoadHeightMap(CoreManager::GetFileSystem()));
        BuildField();
        ++_revision;
    }

    void TerrainComponent::BuildField() {
        _heights.Reset();
        if (_samples.empty()) {
            return;
        }
        if (std::expected<HeightField, String> field = HeightField::FromSamples(_samples, _side, _size)) {
            _heights = New<TerrainHeights>(CarveTerrainStrips(*field, {_strips.data(), _strips.size()}));
        } else {
            LOG_ERROR("TerrainComponent: {}", field.error());
        }
    }

    std::expected<HeightField, String> TerrainComponent::TakeHeightMap() const {
        if (const IntrusivePtr<const HeightMapResource> cached = FindCachedHeightMap()) {
            return MakeHeightField(cached->GetBytes());
        }
        return LoadHeightMap(CoreManager::GetFileSystem());
    }

    IntrusivePtr<const HeightMapResource> TerrainComponent::FindCachedHeightMap() const {
        if (_heightMap.Empty()) {
            return {};
        }
        const IntrusivePtr<IResource> cached = CoreManager::GetResourceManager().GetCache().Get(_heightMap);
        const HeightMapResource* const map = cached ? cached->Cast<HeightMapResource>() : nullptr;
        return IntrusivePtr<const HeightMapResource>(map != nullptr && map->GetState() == ResourceState::Loaded ? map : nullptr);
    }

    std::expected<HeightField, String> TerrainComponent::LoadHeightMap(const FileSystem& files) const {
        const auto bytes = ReadContentBytes(files, _heightMap.ToStringView(), kMaxHeightMapBytes);
        if (!bytes) {
            return std::unexpected(DescribeContentReadError("the height map", _heightMap.ToStringView(), bytes.error()));
        }
        return MakeHeightField({bytes->data(), bytes->size()});
    }

    std::expected<HeightField, String> TerrainComponent::MakeHeightField(Span<const uint8_t> bytes) const {
        std::expected<HeightField, String> field = HeightField::FromR16(bytes, _size, _minHeight, _maxHeight);
        if (!field) {
            return std::unexpected(Format("the height map '{}': {}", _heightMap.ToStringView(), field.error()));
        }
        return field;
    }

    std::expected<void, String> TerrainComponent::SetHeights(Vector<float> samples, uint32_t side) {
        if (const std::expected<HeightField, String> field = HeightField::FromSamples(samples, side, _size); !field) {
            return std::unexpected(field.error());
        }
        _samples = std::move(samples);
        _side = side;
        _isGenerated = true;
        _inputs = MakeInputs();  // so an attach that follows does not read the file over them
        BuildField();
        ++_revision;
        return {};
    }

    const HeightField& TerrainComponent::GetHeightField() const {
        static const HeightField kNoGround;
        return _heights ? _heights->GetField() : kNoGround;
    }

    Vec3 TerrainComponent::GetPlacement() const {
        const SceneNode* const node = TryGetNode();
        if (node == nullptr) {
            return {};
        }
        const Mat4 world = GetSpatialWorld(*node);
        return {world(0, 3), world(1, 3), world(2, 3)};
    }

    Optional<float> TerrainComponent::GetHeightAt(float x, float z) const {
        const Vec3 origin = GetPlacement();
        const Optional<float> height = GetHeightField().HeightAt(x - origin.x, z - origin.z);
        return height ? Optional<float>(origin.y + *height) : std::nullopt;
    }

    Optional<Vec3> TerrainComponent::GetNormalAt(float x, float z) const {
        const Vec3 origin = GetPlacement();
        return GetHeightField().NormalAt(x - origin.x, z - origin.z);
    }

    void TerrainComponent::ReportProblems(const SceneNode& node, ComponentProblems& problems) const {
        uint32_t side = _side;
        if (!(_size.IsFinite() && _size.x > 0.0f && _size.y > 0.0f)) {
            problems.Add(ContentSeverity::Error, "size", "both sides of the size must be above 0: there is no ground");
        } else if (_heightMap.Empty()) {
            if (!_isGenerated) {
                problems.Add(ContentSeverity::Error, "heightMap", "no height map is named: there is no ground");
            }
        } else if (const FileSystem* const files = problems.GetFiles()) {
            if (const std::expected<HeightField, String> loaded = LoadHeightMap(*files); loaded) {
                side = loaded->Side();
            } else {
                problems.Add(ContentSeverity::Error, "heightMap", loaded.error());
            }
        }
        if (!_heightMap.Empty() && !IsHeightMapAsset(_heightMap)) {
            problems.Add(ContentSeverity::Warning, "heightMap",
                         Format("the height map does not end in '{}': a streamed piece reads it as it goes in, and a web page does not download it", kHeightMapFileSuffix));
        }
        // Metres between samples along the coarser axis; 0 while the number of samples is not known
        const float spacing = side > 1 ? std::max(_size.x, _size.y) / static_cast<float>(side - 1) : 0.0f;
        for (size_t i = 0; i < _strips.size(); ++i) {
            const TerrainStrip& strip = _strips[i];
            if (strip.points.size() < 2) {
                problems.Add(ContentSeverity::Warning, "strips", Format("strip {} has fewer than two points: it shapes nothing", i));
            } else if (!(strip.width >= 2.0f * spacing)) {
                problems.Add(ContentSeverity::Warning, "strips", Format("strip {} is narrower than two sample spacings ({} m): the ground does not follow it closely", i, 2.0f * spacing));
            }
        }
        if (!IsOnlyMoved(GetSpatialWorld(node))) {
            problems.Add(ContentSeverity::Warning, "", "the node is turned or scaled: only its position places a terrain");
        }
    }

    Optional<float> FindTerrainHeight(const Scene& scene, float x, float z) {
        const TerrainComponent* const tile = FindTile(scene, x, z);
        return tile != nullptr ? tile->GetHeightAt(x, z) : std::nullopt;
    }

    Optional<Vec3> FindTerrainNormal(const Scene& scene, float x, float z) {
        const TerrainComponent* const tile = FindTile(scene, x, z);
        return tile != nullptr ? tile->GetNormalAt(x, z) : std::nullopt;
    }

    size_t ReloadTerrainHeightMaps(Span<const IntrusivePtr<Scene>> scenes, PoolString path) {
        // Also with no tile to reload: a later attach must not take the old samples
        CoreManager::GetResourceManager().Evict(path.ToStringView());
        size_t count = 0;
        for (const IntrusivePtr<Scene>& scene : scenes) {
            if (SceneSpatialSystem* const system = scene->FindSystem<SceneSpatialSystem>()) {
                count += system->ReloadHeightMaps(path);
            }
        }
        return count;
    }

}  // namespace BECore
