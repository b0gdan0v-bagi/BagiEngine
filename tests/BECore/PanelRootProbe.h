#pragma once

#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Types/Types.h>

namespace BECore::Tests {

    /// The fields of the Preferences panel an agent is refused and the one it is allowed
    struct PanelRootPrefs {
        BE_CLASS(PanelRootPrefs)

        BE_REFLECT_FIELD String externalEditor;
        BE_REFLECT_FIELD bool autostartMcp = false;
        BE_REFLECT_FIELD float fontScale = 1.0f;
    };

    /// What `StringTablePanel.xml` binds that the control tests read and write
    struct PanelRootStrings {
        BE_CLASS(PanelRootStrings)

        BE_REFLECT_FIELD String keyInput;
        BE_REFLECT_FIELD bool loaded = true;
        BE_REFLECT_FIELD bool dirty = false;
    };

}  // namespace BECore::Tests
