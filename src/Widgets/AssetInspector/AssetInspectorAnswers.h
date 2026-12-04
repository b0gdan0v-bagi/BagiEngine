#pragma once

#include <BECore/Memory/ArenaAllocator.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Reflection/TextView.h>
#include <BECore/Resource/AssetKind.h>

namespace BECore {

    // The answers of the `asset_*` control methods. The texts are views into what the handler and the windows hold while the answer is written

    /// `asset_open`
    struct AssetOpenAnswer {
        BE_CLASS(AssetOpenAnswer)

        BE_REFLECT_FIELD PoolString inspector;  ///< empty: the window is the common part alone, or the file is a scene
        BE_REFLECT_FIELD AssetKind kind = AssetKind::None;
        BE_REFLECT_FIELD TextView path;
        BE_REFLECT_FIELD TextView window;  ///< the full name of the ImGui window that shows the file
    };

    /// A window of `asset_inspectors`
    struct AssetInspectorItem {
        BE_CLASS(AssetInspectorItem)

        BE_REFLECT_FIELD bool dirty = false;
        BE_REFLECT_FIELD PoolString inspector;
        BE_REFLECT_FIELD AssetKind kind = AssetKind::None;
        BE_REFLECT_FIELD TextView path;
        BE_REFLECT_FIELD TextView window;
    };

    /// `asset_inspectors`
    struct AssetInspectorsAnswer {
        BE_CLASS(AssetInspectorsAnswer)

        BE_REFLECT_FIELD ArenaVector<AssetInspectorItem> inspectors;
    };

}  // namespace BECore
