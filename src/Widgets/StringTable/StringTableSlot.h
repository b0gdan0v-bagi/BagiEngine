#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Types/Types.h>
#include <BECore/UI/UIPlural.h>
#include <Widgets/PanelAssets/PanelSlots.h>
#include <cstdint>

namespace BECore {

    class StringTablePanelModel;

    /**
     * @brief The drawer of the slot `stringTable`: the keys by languages with a text field per cell, a plural key as a row per form
     *
     * A cell reaches the model when the keyboard leaves it (Enter, a click elsewhere, its row scrolled away) or a command comes,
     * and only when it holds another text than the document: a visit of a missing cell makes no empty translation. The ImGui ids
     * of a cell come from its key, form and language, so they stay while the rows are filtered. A form that a language does not take
     * is a disabled cell.
     */
    class StringTableSlot {
    public:
        explicit StringTableSlot(StringTablePanelModel& model) : _model(model) {}

        /// Registers the slot in the global `PanelSlots`; the handle ends with this object
        void Register();

        /// Writes what the edited cell holds into the model, for what must not leave it out
        void CommitPending();
        /// Forgets what the edited cell holds, for a table that is read again
        void DropPending();
        /// The edited cell holds a text the document does not have yet
        [[nodiscard]] bool HasPendingChange() const;

    private:
        /// The longest text a cell edits, with its terminator; a longer one is read only, or a visit would cut it
        static constexpr size_t kCellBytes = 4096;

        struct CellAddress {
            size_t row = 0;
            size_t language = 0;
            Optional<UIPluralCategory> form;
        };

        void Draw();
        void DrawTable();
        void DrawKey(size_t row, Optional<UIPluralCategory> form, bool differs);
        void DrawCell(size_t row, size_t language, Optional<UIPluralCategory> form);
        /// The room the asset's elements below the table take
        [[nodiscard]] float GetFooterHeight() const;
        /// Where the document has the edited cell; nothing when it no longer does
        [[nodiscard]] Optional<CellAddress> FindEdited() const;

        StringTablePanelModel& _model;
        PanelSlotHandle _slot;
        /// The edited cell: its ImGui id (0: none), what names it in the document and what is typed
        uint32_t _editId = 0;
        String _editKey;
        PoolString _editLanguage;
        Optional<UIPluralCategory> _editForm;
        Array<char, kCellBytes> _editBuffer{};
        /// A field ImGui may still hold active for an edit that is over
        uint32_t _endedId = 0;
        /// The key clicked in this draw, selected after the walk over the rows
        String _clickedKey;
    };

}  // namespace BECore
