#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Types/Types.h>
#include <Widgets/EditorLayout/PanelShell/PanelCatalog.h>
#include <cstdint>

namespace BECore {

    class AppEditorTools;
    class IEditorPanel;
    class PanelShellModel;

    /// One row of the list of all panels
    struct PanelListRow {
        PoolString id;  ///< of a catalogued panel or the Viewport; of an app's debug panel the id of its `view` row
        String title;
        String icon;                 ///< a Lucide name of IconTable
        String line;                 ///< what the panel does; empty when nothing says
        String group;                ///< the category of its menu, "Other" without one
        String command;              ///< the row that opens it; empty for a document's panel
        String window;               ///< the name ImGui knows its window by
        bool open = false;           ///< as the panel says
        Optional<bool> front;        ///< its window is seen, not behind another tab; nothing for a row with no place and in a paged layout, which has no tabs
        Optional<bool> pinned;       ///< nothing for a row that takes no pin
        Optional<PanelPlace> place;  ///< nothing for a row that takes no place
    };

    /**
     * @brief The rows of the list of all panels, for a popup and for an agent: every catalogued panel, the Viewport and the debug panels of the active app. No ImGui
     *
     * A row of the Viewport or of a debug panel has no pin and no place. The rows stand by group, in the order of the menu categories. The texts are made again only
     * when the catalogue's or the tools' version or the query moved; `open`, `pinned`, `place` and `front` are read at every Update, which then allocates nothing.
     */
    class PanelList {
    public:
        /// Keeps the rows whose title, line or group holds @p query, case ignored; empty keeps all
        void SetQuery(StringView query);

        /// Brings the rows up to date; @p tools of the active app, or null
        void Update(const PanelShellModel& model, const AppEditorTools* tools);

        /// Valid until the next Update
        [[nodiscard]] Span<const PanelListRow> GetRows() const {
            return {_rows.data(), _rows.size()};
        }

    private:
        /// What the state of the row at the same index is read from
        struct Source {
            const IEditorPanel* panel = nullptr;  // of a catalogued panel and of the Viewport
            Optional<size_t> appPanel;            // of a debug panel: its index in the app's registry
        };

        [[nodiscard]] bool Matches(const PanelListRow& row) const;
        void Rebuild(const AppEditorTools* tools, const IEditorPanel* viewport);

        Vector<PanelListRow> _rows;
        Vector<Source> _sources;
        String _query;
        const AppEditorTools* _tools = nullptr;
        const IEditorPanel* _viewport = nullptr;
        uint64_t _catalogVersion = 0;
        uint64_t _toolsVersion = 0;
        bool _stale = true;  // no rows yet, or the query moved
    };

}  // namespace BECore
