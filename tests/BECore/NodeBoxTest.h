#pragma once

#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Scene/IComponent.h>

namespace BECore {

    class RectComponent;

}  // namespace BECore

namespace BECore::Tests {

    /// Keeps what its node answered for the rect while the component was attached
    class RectSeenOnAttachComponent : public IComponent {
        BE_CLASS(RectSeenOnAttachComponent)
    public:
        RectSeenOnAttachComponent() = default;
        ~RectSeenOnAttachComponent() override = default;

        void OnAttached() override;

        const RectComponent* seen = nullptr;
    };

}  // namespace BECore::Tests
