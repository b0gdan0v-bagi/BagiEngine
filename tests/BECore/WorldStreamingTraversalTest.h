#pragma once

#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Types/Types.h>

namespace BECore::Tests {

    CORE_ENUM(WorldProbeAct, uint8_t,
              Extend,   ///< adds a piece at a place the focus wants
              Clear,    ///< clears the pieces
              Remove,   ///< takes the world component off its node
              Disable,  ///< disables the world component
              Hide      ///< hides its own node
    )

    /// A component of a piece that changes the world above it as it attaches
    class WorldAttachProbe : public IComponent {
        BE_CLASS(WorldAttachProbe)
    public:
        WorldAttachProbe() = default;
        ~WorldAttachProbe() override = default;

        void OnAttached() override;

    private:
        BE_REFLECT_FIELD WorldProbeAct _act = WorldProbeAct::Extend;
    };

    /// A component outside the world that asks it to load at once while its own node leaves the scene
    class WorldLoadingLeaver : public IComponent {
        BE_CLASS(WorldLoadingLeaver)
    public:
        WorldLoadingLeaver() = default;
        ~WorldLoadingLeaver() override = default;

        void OnDetached() override;
    };

}  // namespace BECore::Tests
