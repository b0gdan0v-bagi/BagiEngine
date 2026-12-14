#pragma once

#include <BECore/Math/Vec4.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Renderer/Material/MaterialResource.h>
#include <BECore/Resource/ResourceHandle.h>

namespace BECore {

    /// The sprite material of one sprite or UI image and the four numbers that are its alone (`CLAUDE.md`, "A sprite shader")
    struct SpriteMaterial {
        BE_CLASS(SpriteMaterial)

    public:
        BE_REFLECT_FIELD BE_FIELD_ATTRS(asset(Material)) PoolString materialPath;  ///< a `.material.xml`; empty: the picture is drawn plain
        BE_REFLECT_FIELD float x = 0.0f;                                           ///< what the four mean is the shader's: its `values`
        BE_REFLECT_FIELD float y = 0.0f;
        BE_REFLECT_FIELD float z = 0.0f;
        BE_REFLECT_FIELD float w = 0.0f;

        /// Takes the file that `materialPath` names. A path already taken costs a comparison and no allocation, and a failure is logged once
        void Load();

        /// The material of the last Load(), null without a path
        [[nodiscard]] MaterialResource* GetResource() const {
            return _resource.Get();
        }

        [[nodiscard]] Vec4 GetValues() const {
            return {x, y, z, w};
        }

    private:
        PoolString _loadedPath;
        ResourceHandle<MaterialResource> _resource;
    };

}  // namespace BECore
