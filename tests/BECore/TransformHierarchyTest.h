#pragma once

#include <BECore/Math/Vec2.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Types/Types.h>

namespace BECore::Tests {

    /// Keeps where its node, and the first child of it, stood while the component was attached
    class PlacesSeenOnAttachComponent : public IComponent {
        BE_CLASS(PlacesSeenOnAttachComponent)
    public:
        PlacesSeenOnAttachComponent() = default;
        ~PlacesSeenOnAttachComponent() override = default;

        void OnAttached() override;

        Optional<Vec2> own;
        Optional<Vec2> child;
    };

}  // namespace BECore::Tests
