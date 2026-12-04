#pragma once

#include <BECore/File/Path.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Resource/AssetKind.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <Widgets/AssetBrowser/AssetReferences.h>
#include <Widgets/AssetInspector/AssetInspector.h>
#include <cstdint>

namespace BECore {

    class AssetInspectorRegistry;
    class FileSystem;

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
        bool focusRequested = true;            ///< the widget brings the window to the front and clears this
        bool closing = false;                  ///< no longer drawn; destroyed by the next `ApplyPending`
    };

    /// What an `Open` did
    CORE_ENUM(AssetOpenOutcome, uint8_t, Opened, Raised, Scene, Refused)

    struct AssetOpenResult {
        AssetOpenOutcome outcome = AssetOpenOutcome::Refused;
        AssetInspectorWindow* window = nullptr;  ///< of `Opened` and `Raised`; valid until `ApplyPending`
        String refusal;                          ///< of `Refused`: a sentence for the person
    };

    /**
     * @brief The windows of the asset inspectors, at most one per asset, with no ImGui
     *
     * The contract of a window's life: `Widgets/AssetInspector/CLAUDE.md`. Main thread only.
     */
    class AssetInspectorHost {
    public:
        AssetInspectorHost() = default;
        AssetInspectorHost(const AssetInspectorHost&) = delete;
        AssetInspectorHost& operator=(const AssetInspectorHost&) = delete;

        /// Opens over @p fileSystem instead of CoreManager's (a test); before the first `Open`, and it must outlive the host
        void SetFileSystem(const FileSystem& fileSystem);
        /// Picks inspectors from @p registry instead of the editor's; it must outlive the host
        void SetRegistry(AssetInspectorRegistry& registry);

        /**
         * @brief Opens the window of the asset @p path, or asks for the focus of the one that is open
         *
         * @p path is accepted only when it is exactly a path the asset catalog lists, which is made again here. A scene file gets no window
         * (`Scene`): the caller shows the Scene Editor.
         */
        [[nodiscard]] AssetOpenResult Open(StringView path);

        /// In the order the windows were opened; those marked `closing` are still here
        [[nodiscard]] Span<const UniquePtr<AssetInspectorWindow>> GetWindows() const {
            return {_windows.data(), _windows.size()};
        }

        /// The window of @p path, or null
        [[nodiscard]] AssetInspectorWindow* Find(StringView path) const;

        /// Marks @p window to be destroyed by the next `ApplyPending`
        static void Close(AssetInspectorWindow& window) {
            window.closing = true;
        }

        /// Looks for the users of the file again: it reads every content source, so on a cause only
        void CheckReferences(AssetInspectorWindow& window) const;

        /// Destroys the windows marked `closing`, with their inspectors. Called between two frames: the draw data of the frame in which a window
        /// closed still names what its inspector drew
        void ApplyPending();

    private:
        [[nodiscard]] const FileSystem& Files() const;
        [[nodiscard]] AssetInspectorRegistry& Registry() const;
        void ReadCommonPart(AssetInspectorWindow& window) const;

        const FileSystem* _fileSystem = nullptr;
        AssetInspectorRegistry* _registry = nullptr;
        Vector<UniquePtr<AssetInspectorWindow>> _windows;
        uint32_t _made = 0;
    };

}  // namespace BECore
