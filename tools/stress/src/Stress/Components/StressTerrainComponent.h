#pragma once

#include <BECore/Math/Color.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Types/Types.h>
#include <Stress/StressSettings.h>
#include <cstdint>

namespace BECore::SceneEvents {
    struct SceneUpdateEvent;
}

namespace BECore::Stress {

    /**
     * @brief The load of terrain: `StressState::GetCount()` tiles of generated land (`TerrainField`), each a child node with a
     * TransformComponent and a TerrainComponent with a road's strip, so a run pays what an app pays.
     * `--stress-terrain-layers` picks what the tiles are drawn with.
     *
     * A count above `kMaxTerrainTiles` draws that many. The tiles are generated child nodes, never saved; they are made and removed only
     * when `StressState::Version()` moved, and a tile that stays is not made again. Camera and light are the scene file's, changed by the
     * flags ApplyStressViewFlags() reads. Does nothing without a stress context (`FindStressContext`).
     */
    class StressTerrainComponent : public IComponent {
        BE_CLASS(StressTerrainComponent, CATEGORY = render)
    public:
        static constexpr Color tint{104, 132, 72, 255};

        StressTerrainComponent() = default;
        ~StressTerrainComponent() override = default;
        bool HasOnDraw() const override {
            return false;
        }

        void OnAttached() override;

    private:
        void OnUpdate(const SceneEvents::SceneUpdateEvent& event);
        void Rebuild(uint32_t count);
        void Spawn(uint32_t index);

        Vector<IntrusivePtr<SceneNode>> _tiles;
        StressTerrainLayers _layers = StressTerrainLayers::Off;
        uint64_t _builtVersion = 0;  // the StressState version the tiles were last brought to; 0 is never a version
    };

}  // namespace BECore::Stress
