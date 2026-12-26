#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Resource/AssetKind.h>
#include <BECore/Types/Types.h>

namespace BECore {

    class AssetInspectorHost;
    class ContentDocuments;
    class FileSystem;

    /// What the host hands the factory of every inspector
    struct AssetInspectorContext {
        PoolString path;  ///< the virtual path of the asset, a listed one
        AssetKind kind = AssetKind::None;
        const FileSystem& fileSystem;  ///< the content the host lists; it outlives the inspector
        ContentDocuments& documents;   ///< the documents of the `doc_*` methods, which an inspector that edits shares; it outlives the inspector
        AssetInspectorHost& host;      ///< for what an inspector writes itself: `Evict`, `AssetFilesChanged`, the height map edits; it outlives the inspector
        bool detail = false;           ///< the inspector draws inside another panel's window, not in one of its own
    };

    /**
     * @brief What the window of one asset, or its detail view inside another panel, shows below the common part
     *
     * One object per window or detail, made by the factory of an `AssetInspectorRegistry` type, so one asset can have two inspectors at once. The
     * interface names no ImGui type, so a test fakes it. The destructor gives back everything the inspector took (a texture, a sound that plays, a
     * claim): it runs between two frames, while the renderer and the ImGui context are alive.
     */
    class IAssetInspector {
    public:
        IAssetInspector() = default;
        IAssetInspector(const IAssetInspector&) = delete;
        IAssetInspector& operator=(const IAssetInspector&) = delete;
        virtual ~IAssetInspector() = default;

        /// Draws below the common part, between the window's `Begin` and `End`; only in a frame in which the window shows
        virtual void Draw() = 0;

        /// The file changed on disk: what was read from it is read again
        virtual void OnFileChanged() = 0;

        /// True while closing or dropping the inspector would lose an edit of the person
        [[nodiscard]] virtual bool HasUnsavedEdits() const {
            return false;
        }

        /// The focus arrived at the window while it shows
        virtual void OnFocusGained() {}

        /// The window does not show in this frame (collapsed, a tab behind another) or was closed: what the focus took is given back. May come every frame
        virtual void OnHidden() {}

        /// An editor command, offered to the open windows in turn until one takes it; true when the inspector did
        virtual bool RunCommand(StringView /*id*/) {
            return false;
        }

        /// True once after the inspector itself wrote its file or read it again: the host then looks at the file as after a notice, also where nothing
        /// watches it. A window is asked between two frames; a detail inside the frame, ahead of its `Draw`, so the `OnFileChanged` that follows comes
        /// there too
        [[nodiscard]] virtual bool TakeFileWritten() {
            return false;
        }
    };

}  // namespace BECore
