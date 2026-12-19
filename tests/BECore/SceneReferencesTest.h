#pragma once

#include <BECore/Reflection/ObjectRef.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Types/Types.h>

namespace BECore::Tests {

    /// A component that only holds references, for the SceneReference* tests
    class SrLinkComponent : public IComponent {
    public:
        BE_CLASS(SrLinkComponent)

        BE_REFLECT_FIELD NodeRef target;
        BE_REFLECT_FIELD ComponentRef<SrLinkComponent> link;
    };

}  // namespace BECore::Tests
