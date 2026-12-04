#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Resource/AssetKind.h>
#include <BECore/Types/Types.h>

namespace BECore {

    class FileSystem;

    /// What the host hands the factory of every inspector
    struct AssetInspectorContext {
        PoolString path;  ///< the virtual path of the asset, a listed one
        AssetKind kind = AssetKind::None;
        const FileSystem& fileSystem;  ///< the content the host lists; it outlives the inspector
    };

    /**
     * @brief What the window of one asset shows below its common part
     *
     * One object per open window, made by the factory of an `AssetInspectorRegistry` type. The interface names no ImGui type, so a test fakes it. The
     * destructor gives back everything the inspector took (a texture, a sound that plays, a claim): it runs between two frames, while the renderer and
     * the ImGui context are alive.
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

        /// The focus arrived at the window
        virtual void OnFocusGained() {}

        /// An editor command sent to the window; true when the inspector took it
        virtual bool RunCommand(StringView /*id*/) {
            return false;
        }
    };

}  // namespace BECore
