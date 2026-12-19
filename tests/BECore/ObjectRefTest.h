#pragma once

#include <BECore/Reflection/ObjectRef.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Reflection/TypeTraits.h>
#include <BECore/Types/Types.h>

namespace BECore::ObjectRefData {

    // Reflected test data of ObjectRefTest.cpp, which includes the .gen.hpp. The names are unique among all test headers: a type is found by its simple name.

    /// The class a component reference of the tests names
    struct OrTarget {
        BE_CLASS(OrTarget)

        BE_REFLECT_FIELD int32_t value = 0;
    };

    struct OrHolder {
        BE_CLASS(OrHolder)

        BE_REFLECT_FIELD NodeRef node;
        BE_REFLECT_FIELD SoftNodeRef softNode;
        BE_REFLECT_FIELD ComponentRef<OrTarget> component;
        BE_REFLECT_FIELD SoftComponentRef<OrTarget> softComponent;
        BE_REFLECT_FIELD AssetRef<ITexture> texture;
        BE_REFLECT_FIELD SoftAssetRef<Font> font;
        BE_REFLECT_FIELD Vector<NodeRef> nodes;
        BE_REFLECT_FIELD Optional<ComponentRef<OrTarget>> maybe;
        BE_REFLECT_FIELD HashMap<String, SoftNodeRef> named;
    };

}  // namespace BECore::ObjectRefData
