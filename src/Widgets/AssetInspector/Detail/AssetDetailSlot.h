#pragma once

#include <BECore/Types/Types.h>
#include <Widgets/AssetInspector/AssetInspectorWindow.h>
#include <Widgets/AssetInspector/ConfigAssetInspector.h>

namespace BECore {

    /// The asset another panel draws inside its own window: a window's state with no window, so `title`, `ordinal`, `placeLike`, `focusRequested` and
    /// `closing` stay unused
    struct AssetInspectorDetail : AssetInspectorWindow {
        bool drawn = false;           ///< drawn since the last `ApplyPending`
        bool focused = false;         ///< the drawing window had the focus when it was last drawn
        bool usesOpen = false;        ///< the person has opened "Used by"
        bool referencesRead = false;  ///< `references` is of the file as it is; false until "Used by" is opened
        bool configOpen = false;      ///< the person has opened "As config"
        /// The section "As config", of a file whose inspector does not edit it as a config; null where there is none. It holds a session only while open
        UniquePtr<ConfigAssetInspector> asConfig;
    };

    /**
     * @brief The one detail of a host and those it replaced that are still alive, with no ImGui
     *
     * A detail that is replaced or closed may be named by the draw data of the frame being built, so it is destroyed only by an `ApplyPending` that
     * finds it not drawn since the one before. The rules: `Widgets/AssetInspector/Detail/CLAUDE.md`.
     */
    class AssetDetailSlot {
    public:
        [[nodiscard]] AssetInspectorDetail* Get() const {
            return _current.get();
        }

        /// @p detail is the current one from now on; the one before is retired
        AssetInspectorDetail& Replace(UniquePtr<AssetInspectorDetail> detail);

        /// Retires the current detail: its inspector hears `OnHidden` now
        void Close();

        /// Once per frame: destroys the retired that were not drawn, and tells a current one that was not drawn that it is hidden
        void ApplyPending();

    private:
        static void Hide(AssetInspectorDetail& detail);

        UniquePtr<AssetInspectorDetail> _current;
        Vector<UniquePtr<AssetInspectorDetail>> _retired;
    };

}  // namespace BECore
