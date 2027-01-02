#include "TerrainSets.h"

#include <BECore/Renderer/Gpu/IGpuDevice.h>
#include <BECore/Scene/Spatial/FrameCostSources.h>
#include <BECore/Scene/Spatial/SceneSpatialSystem.h>
#include <BECore/Terrain/TerrainComponent.h>

namespace BECore {

    namespace {

        struct Names {
            static constexpr auto mesh = "TerrainChunk"_intern;
        };

        /// What is drawn in place of @p chunk, which is not made: the level nearest to it that has a mesh, the finer of two; null without any
        const TerrainChunkSet::Level* FindNearestLevel(TerrainChunkSet& set, const TerrainChunkLevel& chunk) {
            const uint32_t maxLevel = set.cut.grid.maxLevel;
            for (uint32_t away = 1; away <= maxLevel; ++away) {
                if (chunk.level >= away) {
                    if (const TerrainChunkSet::Level& finer = set.At({chunk.chunk, chunk.level - away}); finer.mesh) {
                        return &finer;
                    }
                }
                if (chunk.level + away <= maxLevel) {
                    if (const TerrainChunkSet::Level& coarser = set.At({chunk.chunk, chunk.level + away}); coarser.mesh) {
                        return &coarser;
                    }
                }
            }
            return nullptr;
        }

        float DistanceToTile(const TerrainCut& cut, const Vec3& eyeInTile) {
            float nearest = std::numeric_limits<float>::max();
            for (const Aabb& bounds : cut.bounds) {
                nearest = std::min(nearest, TerrainChunkDistance(bounds, eyeInTile));
            }
            return nearest;
        }

        size_t ByteSize(const MeshData& data) {
            return data.vertices.size() * sizeof(Vertex3D) + data.indices.size() * sizeof(uint32_t);
        }

    }  // namespace

    void TerrainChunkSet::TakeCut(TerrainCut made) {
        cut = std::move(made);
        levels.resize(cut.bounds.size() * (size_t{cut.grid.maxLevel} + 1));
    }

    TerrainPreparation::TerrainPreparation(PassKey<TerrainSets>, TerrainSets& sets, const Vec3& placement, IntrusivePtr<TerrainChunkBuild> build) : _sets(&sets), _placement(placement) {
        _set.build = std::move(build);
        sets._preparations.push_back(this);
    }

    TerrainPreparation::~TerrainPreparation() {
        if (_sets != nullptr) {
            Vector<TerrainPreparation*>& others = _sets->_preparations;
            others.erase(std::remove(others.begin(), others.end(), this), others.end());
        }
    }

    bool TerrainPreparation::TakeMade() {
        if (_isMade || !_set.build) {
            return _isMade;
        }
        if (Optional<TerrainCut> cut = _set.build->TakeCut()) {
            _isMade = true;
            _ground = _set.build->TakeGround();
            _set.heights = _ground.heights;
            _set.TakeCut(std::move(*cut));
            if (_set.build->IsOver()) {
                _set.build.Reset();
            }
        }
        return _isMade;
    }

    TerrainSets::~TerrainSets() {
        for (TerrainPreparation* const preparation : _preparations) {
            preparation->_sets = nullptr;
        }
    }

    void TerrainSets::Add(const TerrainComponent& component, UniquePtr<TerrainPreparation> ahead) {
        Tile& tile = _tiles.emplace_back();
        tile.component = &component;
        // Meshes another scene prepared are of a renderer this one may not know
        if (ahead && ahead->_sets == this && ahead->_set.heights && ahead->_set.heights == component.GetHeights()) {
            tile.shown = std::move(ahead->_set);
            tile.shown.revision = component.GetRevision();
        }
    }

    bool TerrainSets::MayPrepare() const {
        return static_cast<size_t>(std::count_if(_preparations.begin(), _preparations.end(), [](const TerrainPreparation* preparation) { return static_cast<bool>(preparation->_set.build); })) <
               kMaxBuilds;
    }

    UniquePtr<TerrainPreparation> TerrainSets::Prepare(IntrusivePtr<TerrainChunkBuild> build, const Vec3& placement) {
        return MakeUnique<TerrainPreparation>(PassKey<TerrainSets>{}, *this, placement, std::move(build));
    }

    bool TerrainSets::IsPrepared(TerrainPreparation& preparation, bool draws) {
        if (!preparation.TakeMade()) {
            return false;
        }
        if (!draws) {
            preparation._set.build.Reset();
        }
        return !preparation._set.build;
    }

    void TerrainSets::Remove(const TerrainComponent& component) {
        const auto found = std::find_if(_tiles.begin(), _tiles.end(), [&component](const Tile& tile) { return tile.component == &component; });
        if (found != _tiles.end()) {
            _tiles.erase(found);
        }
    }

    bool TerrainSets::Fill(const Vec3& eye, FindDevice findDevice, Report report, Vector<MeshInstance>& instances, Optional<uint64_t> waitFrame, FrameCosts* costs) {
        _asks.clear();
        if (waitFrame) {
            Upload(eye, findDevice, report, *waitFrame);
        }
        bool draws = false;
        for (size_t t = 0; t < _tiles.size(); ++t) {
            Tile& tile = _tiles[t];
            const TerrainComponent& component = *tile.component;
            const IntrusivePtr<const TerrainHeights>& heights = component.GetHeights();
            if (!heights || (!waitFrame && tile.shown.revision != component.GetRevision())) {
                tile.shown = {};
                tile.next = {};
            }
            if (!heights || !SceneSpatialSystem::IsShown(component)) {
                continue;
            }
            IGpuDevice* const device = findDevice();
            if (device == nullptr) {
                continue;
            }
            draws = true;
            TerrainChunkSet& shown = tile.shown;
            if (!tile.next.IsEmpty() && !tile.next.build) {
                shown = std::move(tile.next);
                tile.next = {};
            }
            if (shown.IsEmpty()) {
                shown.heights = heights;
                shown.revision = component.GetRevision();
                shown.TakeCut(CutTerrain(heights->GetField(), component._chunkCells));
            }
            const Vec3 placement = component.GetPlacement();
            const Vec3 eyeInTile = eye - placement;
            const bool isStale = shown.revision != component.GetRevision();
            if (isStale) {
                shown.build.Reset();  // other levels of ground that is about to go
                if (tile.next.IsEmpty()) {
                    _asks.push_back({.tile = t, .distance = DistanceToTile(shown.cut, eyeInTile)});
                }
            }
            const Mat4 model = Mat4::Translation(placement);
            const Material material = component.MakeMaterial();
            const size_t first = instances.size();
            for (size_t i = 0; i < shown.cut.bounds.size(); ++i) {
                const TerrainChunkLevel chunk{i, SelectTerrainLevel(shown.cut.bounds[i], eyeInTile, component._lodDistance, shown.cut.grid.maxLevel)};
                const TerrainChunkSet::Level* drawn = &shown.At(chunk);
                if (drawn->state != TerrainLevelState::Made) {
                    const TerrainChunkSet::Level* const instead = waitFrame ? FindNearestLevel(shown, chunk) : nullptr;
                    if (instead == nullptr) {
                        // A hole in the ground is worse than a long frame
                        MakeMesh(*device, MakeTerrainChunk(shown.heights->GetField(), shown.cut.grid, chunk), shown.At(chunk), report);
                    } else {
                        if (!isStale && drawn->state == TerrainLevelState::Absent) {
                            _asks.push_back({t, chunk, TerrainChunkDistance(shown.cut.bounds[i], eyeInTile)});
                        }
                        drawn = instead;
                    }
                }
                if (drawn->mesh) {
                    instances.push_back({drawn->mesh.Get(), material, model});
                    instances.back().receiveDecals = component._receiveDecals;
                }
            }
            if (costs != nullptr) {
                const uint32_t source = costs->FindOrAddSource(&component, MakeFrameCostSource(FrameCostKind::Terrain, component));
                for (size_t i = first; i < instances.size(); ++i) {
                    costs->NameInstances(i, 1, source);
                }
            }
        }
        StartBuilds(eye);
        // With nothing to draw on, what is on the way stays there, and no frame would show it
        return waitFrame && draws && (!_asks.empty() || std::any_of(_tiles.begin(), _tiles.end(), [](const Tile& tile) { return tile.shown.build || tile.next.build; }));
    }

    void TerrainSets::Upload(const Vec3& eye, FindDevice findDevice, Report report, uint64_t frame) {
        if (_uploadFrame != frame) {
            _uploadFrame = frame;
            _uploadedBytes = 0;
        }
        while (true) {
            TerrainChunkSet* set = nullptr;
            float distance = 0.0f;
            const auto consider = [&set, &distance, &eye](TerrainChunkSet& candidate, const Vec3& placement) {
                const TerrainChunkLevel* const made = candidate.build->FindMade();
                if (made == nullptr) {
                    return;
                }
                const float away = TerrainChunkDistance(candidate.cut.bounds[made->chunk], eye - placement);
                if (set == nullptr || away < distance) {
                    set = &candidate;
                    distance = away;
                }
            };
            for (Tile& tile : _tiles) {
                for (TerrainChunkSet* const candidate : {&tile.shown, &tile.next}) {
                    if (!candidate->build) {
                        continue;
                    }
                    if (Optional<TerrainCut> cut = candidate->build->TakeCut()) {
                        candidate->TakeCut(std::move(*cut));
                    }
                    consider(*candidate, tile.component->GetPlacement());
                }
            }
            for (TerrainPreparation* const preparation : _preparations) {
                if (preparation->TakeMade() && preparation->_set.build) {
                    consider(preparation->_set, preparation->_placement);
                }
            }
            if (set == nullptr) {
                return;
            }
            TerrainChunkSet::Level& level = set->At(*set->build->FindMade());
            // A draw that could not wait may have made it meanwhile
            if (level.state != TerrainLevelState::Made) {
                const MeshData& mesh = set->build->GetMesh();
                const size_t bytes = ByteSize(mesh);
                if (_uploadedBytes != 0 && _uploadedBytes + bytes > kMaxUploadBytesPerFrame) {
                    return;
                }
                IGpuDevice* const device = findDevice();
                if (device == nullptr) {
                    return;
                }
                _uploadedBytes += bytes;
                MakeMesh(*device, mesh, level, report);
            }
            set->build->DropMesh();
            if (set->build->IsOver()) {
                set->build.Reset();
            }
        }
    }

    void TerrainSets::StartBuilds(const Vec3& eye) {
        if (_asks.empty()) {
            return;
        }
        const auto isBuilding = [](const Tile& tile) { return tile.shown.build || tile.next.build; };
        auto running = static_cast<size_t>(std::count_if(_tiles.begin(), _tiles.end(), isBuilding));
        if (running >= kMaxBuilds) {
            return;
        }
        std::sort(_asks.begin(), _asks.end(), [](const Ask& left, const Ask& right) { return left.distance < right.distance; });
        for (size_t i = 0; i < _asks.size() && running < kMaxBuilds; ++i) {
            Tile& tile = _tiles[_asks[i].tile];
            // Also true for the later chunks of a tile whose build was started for its nearest one
            if (isBuilding(tile)) {
                continue;
            }
            ++running;
            if (!_asks[i].chunk) {
                const TerrainComponent& component = *tile.component;
                tile.next.heights = component.GetHeights();
                tile.next.revision = component.GetRevision();
                tile.next.build = TerrainChunkBuild::StartTile(tile.next.heights, component._chunkCells, TerrainView{eye - component.GetPlacement(), component._lodDistance});
                continue;
            }
            Vector<TerrainChunkLevel> chunks;
            for (size_t j = i; j < _asks.size(); ++j) {
                if (_asks[j].tile == _asks[i].tile) {
                    chunks.push_back(*_asks[j].chunk);
                    tile.shown.At(chunks.back()).state = TerrainLevelState::Asked;
                }
            }
            tile.shown.build = TerrainChunkBuild::StartChunks(tile.shown.heights, tile.shown.cut.grid, std::move(chunks));
        }
    }

    void TerrainSets::MakeMesh(IGpuDevice& device, const MeshData& data, TerrainChunkSet::Level& level, Report report) {
        level.state = TerrainLevelState::Made;
        level.mesh = Mesh::Create(device, data, Names::mesh);
        if (!level.mesh) {
            report(String("the renderer did not make the mesh of a terrain chunk"));
        }
    }

    bool TerrainSets::ShowsDrawable() const {
        return std::any_of(_tiles.begin(), _tiles.end(), [](const Tile& tile) { return tile.component->GetHeights() && SceneSpatialSystem::IsShown(*tile.component); });
    }

    bool TerrainSets::HoldsMeshes() const {
        return !_preparations.empty() || std::any_of(_tiles.begin(), _tiles.end(), [](const Tile& tile) { return !tile.shown.IsEmpty(); });
    }

    void TerrainSets::Release() {
        for (Tile& tile : _tiles) {
            tile.shown = {};
            tile.next = {};
        }
        // What a build goes on making is of no device; the first draw makes what was uploaded again
        for (TerrainPreparation* const preparation : _preparations) {
            for (TerrainChunkSet::Level& level : preparation->_set.levels) {
                level = {};
            }
        }
    }

}  // namespace BECore
