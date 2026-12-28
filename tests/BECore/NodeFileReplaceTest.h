#pragma once

#include <BECore/Reflection/ObjectRef.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/UI/UIComponent.h>

namespace BECore::Tests {

    /// A reference held by a component of a canvas element
    class NfRefPart : public UIComponent {
        BE_CLASS(NfRefPart)
    public:
        BE_REFLECT_FIELD NodeRef target;
    };

    /// A reference held by a node itself
    class NfRefNode : public SceneNode {
        BE_CLASS(NfRefNode)
    public:
        BE_REFLECT_FIELD NodeRef focus;
    };

}  // namespace BECore::Tests
