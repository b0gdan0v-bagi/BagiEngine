#pragma once

#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore {

    /// What of a layout file an import did not take; `name` is that of the node in the file, empty for the whole file
    struct SceneImportSkipAnswer {
        BE_CLASS(SceneImportSkipAnswer)

        BE_REFLECT_FIELD String name;
        BE_REFLECT_FIELD String reason;
    };

    /// The answer of `scene_import_layout` (`SceneControlImport.cpp`). The paths are those after the call
    struct SceneImportLayoutAnswer {
        BE_CLASS(SceneImportLayoutAnswer)

        /// Every node the call made, the layout root included, parents first
        BE_REFLECT_FIELD Vector<String> added;
        /// Whether the call recorded a step
        BE_REFLECT_FIELD bool changed = false;
        /// Of the layout root
        BE_REFLECT_FIELD uint64_t id = 0;
        /// The authored nodes below the layout root that no node of the file is
        BE_REFLECT_FIELD Vector<String> kept;
        /// The path of the layout root
        BE_REFLECT_FIELD String node;
        BE_REFLECT_FIELD Vector<SceneImportSkipAnswer> skipped;
        /// The nodes of an earlier import that the call changed
        BE_REFLECT_FIELD Vector<String> updated;
    };

}  // namespace BECore
