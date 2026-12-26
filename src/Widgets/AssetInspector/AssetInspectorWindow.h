#pragma once

#include <BECore/File/Path.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Resource/AssetKind.h>
#include <BECore/Types/Types.h>
#include <Widgets/AssetBrowser/AssetReferences.h>
#include <Widgets/AssetInspector/AssetInspector.h>
#include <cstdint>

namespace BECore {

    /// The open window of one asset: what the host keeps and the widget draws
    struct AssetInspectorWindow {
        PoolString path;  ///< virtual
        AssetKind kind = AssetKind::None;
        PoolString inspectorId;                ///< empty: no type takes the file, and the window is the common part alone
        UniquePtr<IAssetInspector> inspector;  ///< null with an empty `inspectorId`
        String title;                          ///< what `ImGui::Begin` gets: `<file name>###AssetInspector/<virtual path>`
        Path file;                             ///< the real file
        AssetReferences references;            ///< who uses the file, as of the open or the last `CheckReferences`
        uint32_t ordinal = 0;                  ///< how many windows the host made before this one
        String placeLike;                      ///< of a renamed asset: the title of the window whose place this one takes at its first draw, which clears it
        bool focusRequested = true;            ///< the widget brings the window to the front and clears this
        bool changed = false;                  ///< the file may have changed: the next `ApplyPending` looks
        bool missing = false;                  ///< the file is gone, and the window stays for the unsaved edits of its inspector
        bool closing = false;                  ///< no longer drawn; destroyed by the next `ApplyPending`
    };

}  // namespace BECore
