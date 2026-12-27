#include "TerrainSets.h"

#include <BECore/Renderer/Gpu/IGpuDevice.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Scene/Spatial/FrameCostSources.h>
#include <BECore/Scene/Spatial/SceneSpatialSystem.h>
#include <BECore/Terrain/TerrainComponent.h>

namespace BECore {

    namespace {

        struct Names {
            static constexpr auto mesh = "TerrainChunk"_intern;
        };

    }  // namespace

    void TerrainSets::Add(const TerrainComponent& component) {
        _tiles.emplace_back().component = &component;
    }

    void TerrainSets::Remove(const TerrainComponent& component) {
        const auto found = std::find_if(_tiles.begin(), _tiles.end(), [&component](const Tile& tile) { return tile.component == &component; });
        if (found != _tiles.end()) {
            Retire(*found);
            _tiles.erase(found);
        }
    }

    void TerrainSets::Fill(IRenderer& renderer, const Vec3& eye, FindDevice findDevice, Report report, Vector<MeshInstance>& instances, FrameCosts* costs) {
        for (Tile& tile : _tiles) {
            if (tile.revision != 0 && tile.revision != tile.component->GetRevision()) {
                Retire(tile);
            }
        }
        if (!_retired.empty()) {
            renderer.WaitIdle();
            _retired.clear();
        }
        for (Tile& tile : _tiles) {
            const TerrainComponent& component = *tile.component;
            const HeightField& field = component.GetHeightField();
            if (field.IsEmpty() || !SceneSpatialSystem::IsShown(component)) {
                continue;
            }
            IGpuDevice* const device = findDevice();
            if (device == nullptr) {
                continue;
            }
            if (tile.revision == 0) {
                Cut(tile);
            }
            const Vec3 placement = component.GetPlacement();
            const Vec3 eyeInTile = eye - placement;
            const Mat4 model = Mat4::Translation(placement);
            const Material material = component.MakeMaterial();
            const size_t levelCount = size_t{tile.grid.maxLevel} + 1;
            const size_t first = instances.size();
            for (uint32_t row = 0; row < tile.grid.count; ++row) {
                for (uint32_t column = 0; column < tile.grid.count; ++column) {
                    const size_t chunk = size_t{row} * tile.grid.count + column;
                    const uint32_t level = SelectTerrainLevel(tile.bounds[chunk], eyeInTile, component._lodDistance, tile.grid.maxLevel);
                    Level& slot = tile.levels[chunk * levelCount + level];
                    if (!slot.isAsked) {
                        slot.isAsked = true;
                        slot.mesh = Mesh::Create(*device, MakeTerrainChunk(field, tile.grid, column, row, level), Names::mesh);
                        if (!slot.mesh) {
                            report(String("the renderer did not make the mesh of a terrain chunk"));
                        }
                    }
                    if (slot.mesh) {
                        instances.push_back({slot.mesh.Get(), material, model});
                        instances.back().receiveDecals = component._receiveDecals;
                    }
                }
            }
            if (costs != nullptr) {
                const uint32_t source = costs->FindOrAddSource(&component, MakeFrameCostSource(FrameCostKind::Terrain, component));
                for (size_t i = first; i < instances.size(); ++i) {
                    costs->NameInstances(i, 1, source);
                }
            }
        }
    }

    bool TerrainSets::ShowsDrawable() const {
        return std::any_of(_tiles.begin(), _tiles.end(), [](const Tile& tile) { return !tile.component->GetHeightField().IsEmpty() && SceneSpatialSystem::IsShown(*tile.component); });
    }

    bool TerrainSets::HoldsMeshes() const {
        return !_retired.empty() || std::any_of(_tiles.begin(), _tiles.end(), [](const Tile& tile) { return tile.revision != 0; });
    }

    void TerrainSets::Release() {
        for (Tile& tile : _tiles) {
            Retire(tile);
        }
        _retired.clear();
    }

    void TerrainSets::Cut(Tile& tile) {
        const HeightField& field = tile.component->GetHeightField();
        tile.grid = MakeTerrainChunkGrid(field, tile.component->_chunkCells);
        tile.bounds.reserve(size_t{tile.grid.count} * tile.grid.count);
        for (uint32_t row = 0; row < tile.grid.count; ++row) {
            for (uint32_t column = 0; column < tile.grid.count; ++column) {
                tile.bounds.push_back(TerrainChunkBounds(field, tile.grid, column, row));
            }
        }
        tile.levels.resize(tile.bounds.size() * (size_t{tile.grid.maxLevel} + 1));
        tile.revision = tile.component->GetRevision();
    }

    void TerrainSets::Retire(Tile& tile) {
        for (Level& level : tile.levels) {
            if (level.mesh) {
                _retired.push_back(std::move(level.mesh));
            }
        }
        tile.levels.clear();
        tile.bounds.clear();
        tile.revision = 0;
    }

}  // namespace BECore
