#include "StressTerrainComponent.h"

#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Terrain/TerrainComponent.h>
#include <Events/SceneEvents.h>
#include <Generated/StressTerrainComponent.gen.hpp>
#include <Stress/StressContext.h>
#include <Stress/StressViewFlags.h>
#include <Stress/TerrainField.h>

namespace BECore::Stress {

    namespace {

        struct TerrainNames {
            static constexpr auto tile = "Tile"_intern;
        };

        constexpr uint32_t kChunkCells = 16;
        constexpr float kLodDistance = 48.0f;

    }  // namespace

    void StressTerrainComponent::OnAttached() {
        SubscribeInScene<SceneEvents::SceneUpdateEvent, &StressTerrainComponent::OnUpdate>(this);
    }

    void StressTerrainComponent::OnUpdate(const SceneEvents::SceneUpdateEvent& /*event*/) {
        const StressContext* const context = FindStressContext(GetScene());
        if (context == nullptr || context->GetState().Version() == _builtVersion) {
            return;
        }
        if (_builtVersion == 0) {
            ApplyStressViewFlags(GetScene(), context->GetSettings(), StressViewNames::gradeLut);
        }
        _builtVersion = context->GetState().Version();
        Rebuild(context->GetState().GetCount());
    }

    void StressTerrainComponent::Rebuild(uint32_t count) {
        const uint32_t needed = std::min(count, kMaxTerrainTiles);
        while (_tiles.size() > needed) {
            GetNode().RemoveChild(_tiles.back().Get());
            _tiles.pop_back();
        }
        _tiles.reserve(needed);
        while (_tiles.size() < needed) {
            Spawn(static_cast<uint32_t>(_tiles.size()));
        }
    }

    void StressTerrainComponent::Spawn(uint32_t index) {
        const Vec3 middle = PlaceTerrainTile(index);
        const auto transform = New<TransformComponent>();
        transform->SetPosition(middle);

        const auto terrain = New<TerrainComponent>();
        terrain->_size = {kTerrainTileSize, kTerrainTileSize};
        terrain->_chunkCells = kChunkCells;
        terrain->_lodDistance = kLodDistance;
        terrain->_material.tint = tint;
        terrain->_strips.push_back(MakeTerrainRoad(middle));
        // After the size and the strips, which the ground is made with
        if (const auto taken = terrain->SetHeights(MakeTerrainHeights(middle), kTerrainTileSide); !taken) {
            LOG_ERROR("StressTerrainComponent: {}", taken.error());
        }

        IntrusivePtr<SceneNode> node = GetNode().AddChild(TerrainNames::tile);
        node->AddComponent(transform);
        node->AddComponent(terrain);
        _tiles.push_back(std::move(node));
    }

}  // namespace BECore::Stress
