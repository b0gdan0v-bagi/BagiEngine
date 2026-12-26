#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/Singleton.h>
#include <BECore/Widgets/PanelAssets/PanelAsset.h>
#include <Widgets/EditorLayout/EditorPanelRegistry.h>
#include <cstdint>

namespace BECore {

    /// One panel a person can open
    struct PanelCatalogEntry {
        PoolString id;
        String window;                          ///< what ImGui knows the window by
        String label;                           ///< of its tab
        String icon;                            ///< a Lucide name of IconTable
        String command;                         ///< the row that opens it; empty for a document's panel, which comes and goes with its document
        PanelPlace place = PanelPlace::Bottom;  ///< where it stands until the person moves it; never `Default`
        uint32_t pin = 0;                       ///< its order among the tabs that are always there; 0: not pinned
        IEditorPanel* panel = nullptr;
        String description;  ///< one sentence on what it does
        String category;     ///< the menu folder, by which the list of panels groups it; empty for none
        float width = 0.0f;  ///< of its window when it is moved out of the dock; 0: the editor's default
        float height = 0.0f;
    };

    class PanelCatalog;

    /// The entry of a panel in the catalogue; it is removed when the handle ends. Move-only
    class PanelCatalogHandle {
    public:
        PanelCatalogHandle() = default;
        ~PanelCatalogHandle();

        PanelCatalogHandle(const PanelCatalogHandle&) = delete;
        PanelCatalogHandle& operator=(const PanelCatalogHandle&) = delete;
        PanelCatalogHandle(PanelCatalogHandle&& other) noexcept;
        PanelCatalogHandle& operator=(PanelCatalogHandle&& other) noexcept;

        /// Removes the entry now (a no-op for an empty handle)
        void Reset();

        /// Whether it holds an entry
        explicit operator bool() const {
            return _token != 0;
        }

    private:
        friend class PanelCatalog;
        explicit PanelCatalogHandle(uint64_t token) : _token(token) {}

        uint64_t _token = 0;
    };

    /**
     * @brief Every panel a person can open, listed by the panels themselves, so a new panel needs no second table. No ImGui
     *
     * A panel is listed only where the host can run it, so an entry means "available". Main thread only, so it takes no lock.
     */
    class PanelCatalog : public Singleton<PanelCatalog> {
    public:
        PanelCatalog() = default;

        /// Lists @p entry; its panel must outlive the handle
        [[nodiscard]] PanelCatalogHandle Register(PanelCatalogEntry entry);

        /// The entry listed first under @p id, or null; valid until one is added or removed
        [[nodiscard]] const PanelCatalogEntry* Find(PoolString id) const;

        /// In the order of registration; valid until one is added or removed
        [[nodiscard]] Span<const PanelCatalogEntry> GetEntries() const {
            return {_entries.data(), _entries.size()};
        }

        /// Moves at every entry added or removed, so a reader makes its lists again only then
        [[nodiscard]] uint64_t GetVersion() const {
            return _version;
        }

    private:
        friend class PanelCatalogHandle;

        void Unregister(uint64_t token);

        Vector<PanelCatalogEntry> _entries;
        Vector<uint64_t> _tokens;  // of the entry at the same index
        uint64_t _nextToken = 1;
        uint64_t _version = 1;
    };

    /**
     * @brief The entry of the window of @p asset; nothing where it is no panel a person opens
     *
     * That is a dialog host, a bar, a panel whose command the host does not offer, and one with no command unless @p hosted says that a document makes it.
     */
    [[nodiscard]] Optional<PanelCatalogEntry> MakePanelCatalogEntry(const PanelAsset& asset, IEditorPanel& panel, bool hosted);

}  // namespace BECore
