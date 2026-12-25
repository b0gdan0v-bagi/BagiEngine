#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Utils/FunctionRef.h>
#include <Widgets/EditorLayout/Find/FindModel.h>

namespace BECore {

    /**
     * @brief Goes where a chosen row of the search leads, by the events a click elsewhere emits. Called after the list's popup is closed, in a frame
     *
     * A panel is `phone.open` in a paged layout, else @p showPanel gets its id. A scene is `scene.open`, a file the reveal of the Files panel, a node is
     * selected in the Scene Editor (one that is gone from the active scene is a toast), a command runs.
     */
    void JumpToFound(const FindKey& key, FunctionRef<void(PoolString)> showPanel);

}  // namespace BECore
