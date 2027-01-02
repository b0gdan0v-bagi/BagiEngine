#pragma once

#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore::SceneEvents {
    struct SceneUpdateEvent;
}

namespace BECore::Stress {

    /**
     * @brief The load of a streamed world: gives the WorldStreamingComponent of its node `StressState::GetCount()` pieces, each the same tile of
     * ground with a road and a collider, and moves the scene's camera over them (`RideField`), so that tiles come and go all the time.
     *
     * A count above `kMaxRideTiles` makes that many. The camera stands at the start of the path until the world around it is loaded; then the scene is
     * ready to measure (StressContext::SetReadyToMeasure) and the camera goes on by one step every update. When `StressState::Version()` moves, the ride
     * starts again. Does nothing without a stress context (`FindStressContext`) or without the WorldStreamingComponent.
     */
    class StressRideComponent : public IComponent {
        BE_CLASS(StressRideComponent, CATEGORY = logic)
    public:
        StressRideComponent() = default;
        ~StressRideComponent() override = default;
        bool HasOnDraw() const override {
            return false;
        }

        void OnAttached() override;

        /// The step of the path the camera stands at
        uint64_t GetRideFrame() const {
            return _frame;
        }

    private:
        void OnUpdate(const SceneEvents::SceneUpdateEvent& event);
        void PlaceCamera() const;

        uint32_t _count = 0;
        uint64_t _frame = 0;
        uint64_t _builtVersion = 0;  // the StressState version the pieces were last made for; 0 is never a version
    };

}  // namespace BECore::Stress
