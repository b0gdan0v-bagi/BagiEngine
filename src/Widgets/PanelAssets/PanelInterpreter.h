#pragma once

#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Types/Types.h>
#include <BECore/Widgets/PanelAssets/PanelAsset.h>
#include <BECore/Widgets/PanelAssets/PanelBindingReader.h>
#include <BECore/Widgets/PanelAssets/PanelBindingWriter.h>
#include <BECore/Widgets/PanelAssets/PanelControlSurface.h>
#include <BECore/Widgets/PanelAssets/PanelDataSources.h>
#include <BECore/Widgets/PanelAssets/PanelElements.h>
#include <BECore/Widgets/PanelAssets/SingleFieldVisitor.h>
#include <Widgets/PanelAssets/PanelDrawSupport.h>
#include <Widgets/PanelAssets/PanelSlots.h>
#include <Widgets/PanelAssets/PreparedPanel.h>
#include <Widgets/SceneEditor/ImGuiPropertyVisitor.h>

namespace BECore {

    /// What a frame of the panel asked for: the click of one button, to be emitted after the walk
    struct PanelDrawResult {
        bool clicked = false;
        String command;
        String argument;

        /// Keeps the capacity of both texts, so a later click in a steady frame allocates nothing
        void Clear() {
            clicked = false;
            command.clear();
            argument.clear();
        }
    };

    /**
     * @brief Draws a `PanelAsset` on ImGui inside the window the caller has begun
     *
     * `Prepare` parses every binding text once per asset; then `Draw`, once a frame, reads the bound values and draws, and allocates nothing in a
     * steady frame. A value that cannot be read is a `?`, never an error.
     *
     * **A click is noted, not run.** The walk may be over the very list a command changes, so `Draw` only puts the command and the argument into
     * the `PanelDrawResult`; the caller emits `EditorCommandEvent` after the call.
     *
     * Ids, conditions and how each element behaves: `src/Widgets/PanelAssets/CLAUDE.md`, "The interpreter".
     * Main thread only; needs an ImGui frame in progress.
     */
    class PanelInterpreter {
    public:
        /// The bytes a text field holds, the terminator included: room for the longest text a panel edits (the Sprite Library's list of names)
        static constexpr size_t kInputBufferSize = kPanelInputMaxBytes + 1;

        PanelInterpreter();

        PanelInterpreter(const PanelInterpreter&) = delete;
        PanelInterpreter& operator=(const PanelInterpreter&) = delete;

        /// Holds @p asset and prepares its tree; null draws nothing. Call again only when the asset changed (it allocates)
        void Prepare(IntrusivePtr<PanelAsset> asset);

        /// The text of @p bind was written from outside its field. ImGui writes the text of the field with the keyboard back over the bound one, which would undo the
        /// write: the next Draw() makes that field read the bound text again. Several writes may come before one Draw(), and each counts
        void NoteOutsideWrite(StringView bind);

        /// Draws the prepared asset. @p slots is where a `PanelSlot` finds its drawer (null: the global `PanelSlots`, when it exists). Clears @p result first
        void Draw(const PanelDataSources& sources, PanelDrawResult& result, PanelSlots* slots = nullptr);

        /// Where the chord of an item's command and the check marks of category rows come from; null (the default) shows neither. Not owned: the caller keeps it alive while it draws
        void SetChordText(PanelChordText* chords) {
            _chords = chords;
        }

        /// Whether @p element is a kind the interpreter really draws (not an unknown class)
        [[nodiscard]] static bool CanDraw(const PanelElement& element);

        [[nodiscard]] bool IsPrepared() const {
            return static_cast<bool>(_asset);
        }

    private:
        void PrepareElements(const Vector<IntrusivePtr<PanelElement>>& elements, Vector<PreparedElement>& out);
        /// Fills the fresh @p prepared of @p element, its children included
        void PrepareElement(const IntrusivePtr<PanelElement>& element, PreparedElement& prepared);
        /// The part of `PrepareElement` for the elements that hold others
        void PrepareContainer(const IntrusivePtr<PanelElement>& element, PreparedElement& prepared);
        static void PrepareCategoryRows(const String& categoryName, Vector<uint32_t>& out);

        void DrawElements(Span<const PreparedElement> elements);
        void DrawElement(const PreparedElement& prepared);
        void DrawSection(const PreparedElement& prepared);
        void DrawRow(const PreparedElement& prepared);
        void DrawOverflowRow(const PreparedElement& prepared);
        /// How many of the children of an overflow row before its dropdown fit the width that is free
        [[nodiscard]] size_t CountFitting(const PreparedElement& row);
        void DrawTextLine(const PreparedElement& prepared);
        void DrawLines(bool wrap, StringView shown) const;
        void DrawButton(const PreparedElement& prepared);
        /// The button of an element with a `textBind`: the bound text, or @p literal when it does not read, after the glyph, under the element's id whatever it says
        [[nodiscard]] bool DrawBoundLabelButton(const PreparedElement& prepared, StringView literal, float widthPixels);
        void DrawInput(const PreparedElement& prepared);
        void DrawCheckbox(const PreparedElement& prepared);
        void DrawRadio(const PreparedElement& prepared);
        /// Writes a radio's `value` into its field: a number as it is, a word as its index among the enum's names (nothing when the enum lacks it)
        void WriteRadioValue(const PreparedElement& prepared);
        void DrawCombo(const PreparedElement& prepared);
        void DrawNumber(const PreparedElement& prepared);
        /// A number as a drag or a slider, written at every change
        void DrawDraggedNumber(const PreparedElement& prepared, double value, bool integer);
        /// A number with `input`: a typed field, written (clamped) and its `commitCommand` noted only when the user confirms or leaves it after an edit
        void DrawTypedNumber(const PreparedElement& prepared, double value, bool integer);
        /// A number with `stepper`: a typed field with - and + buttons, written (clamped) at every change
        void DrawStepperNumber(const PreparedElement& prepared, double value, bool integer);
        /// The combo of an enum with no `items`: its names, the index of the value held
        void DrawEnumCombo(const PreparedElement& prepared);
        /// The combo over a list: the value is an index into it or the text of one of its rows
        void DrawListCombo(const PanelCombo& combo, const PreparedElement& prepared);
        /// Writes the enumerator @p name into an enum field, which reads as its name and takes only an index; nothing when it names none
        void WriteEnumName(const PanelBinding& binding, StringView name);
        void DrawField(const PreparedElement& prepared, bool openCompound);
        void DrawTable(const PreparedElement& prepared);
        void DrawCell(const PreparedColumn& prepared, const PanelBinding& list, size_t row);
        void DrawRows(const PreparedElement& prepared, size_t rows, bool clipped);
        void DrawButtonCell(const PreparedColumn& prepared, const PanelBinding& list, size_t row);
        void DrawInputCell(const PreparedColumn& prepared, const PanelBinding& list, size_t row);
        void DrawCheckboxCell(const PreparedColumn& prepared, const PanelBinding& list, size_t row);
        void DrawSlot(const PreparedElement& prepared);
        void DrawChild(const PreparedElement& prepared);
        void DrawPopup(const PreparedElement& prepared);
        /// Takes the popups this frame's walk did not reach off ImGui's stack
        void CloseUnreachedPopups();
        /// @p overflowed are the children of an overflow row that did not fit it, drawn above the dropdown's own
        void DrawDropdown(const PreparedElement& prepared, Span<const PreparedElement> overflowed);
        void DrawProgress(const PreparedElement& prepared);
        void DrawTabs(const PreparedElement& prepared);
        void DrawTab(const PreparedElement& prepared);
        void DrawMenu(const PreparedElement& prepared);
        void DrawCategoryRows(const PreparedElement& prepared);
        void DrawMenuItem(const PreparedElement& prepared);
        void DrawMenuItems(const PreparedElement& prepared);

        [[nodiscard]] bool IsVisible(const PreparedElement& prepared);
        /// @p whenUnreadable is what a condition that is bad or has a term that cannot be read counts as; an empty one is true
        [[nodiscard]] bool ReadCondition(const PreparedCondition& condition, bool whenUnreadable = true);
        /// The text of the cell @p path of a row as a command's argument; false when it names a path that cannot be read
        [[nodiscard]] bool ReadArgument(const PanelBinding& list, size_t row, StringView path, StringView& out);
        /// The bool cell @p path of a row; true when @p path is empty or cannot be read, so a broken binding is seen and not hidden
        [[nodiscard]] bool ReadRowCondition(const PanelBinding& list, size_t row, StringView path);
        /// Whether the bool cell @p path of a row reads true (a selected row, a combo's separator row); false when it is empty or cannot be read
        [[nodiscard]] bool ReadRowFlag(const PanelBinding& list, size_t row, StringView path);
        /// Copies @p current into `_inputBuffer`, cut at a character boundary when it does not fit
        void FillInputBuffer(StringView current);
        /// A field shows a longer text cut and read-only: an edit of it would keep only what the buffer holds
        [[nodiscard]] static bool FitsInputBuffer(StringView text) {
            return text.size() < kInputBufferSize;
        }
        /// Shows @p current in a text field under @p label, @p widthPixels wide (0: ImGui's default item width); true when the user changed it (with @p enterOnly: pressed
        /// Enter), the new text being in `_inputBuffer`
        [[nodiscard]] bool DrawTextBox(const char* label, StringView current, const char* hint, float widthPixels, bool enterOnly = false);
        /// The tooltip of the last item, while it is hovered (also disabled): the text of the element's `tooltipBind` when it reads, else its `tooltip`; @p note on a line after it
        void ElementTooltip(const PreparedElement& prepared, StringView note = {});
        /// The tooltip of the last item drawn for a row of @p list (a table's cell, a combo's row): the text at @p path of the row when it reads, else @p literal
        void RowTooltip(StringView literal, const PanelBinding& list, size_t row, StringView path);
        /// What a combo shows closed: the text of its `previewBind` when it reads, else @p chosen
        [[nodiscard]] const char* ComboPreview(const PreparedElement& prepared, const String& chosen);
        void NoteClick(StringView command, StringView argument);
        /// Makes `_label` from @p glyph (may be null), @p text and `###` @p id: the text may change with the data and the control keeps its ImGui id
        void BuildStableLabel(const char* glyph, StringView text, StringView id);
        /// The chord text of @p command in `_chordScratch`, null when there is none or no provider
        [[nodiscard]] const char* ChordOf(StringView command);

        IntrusivePtr<PanelAsset> _asset;
        Vector<PreparedElement> _elements;
        /// The popups of `_elements`, found at `Prepare` so the frame does not search the tree for them
        Vector<const PreparedElement*> _popups;
        PanelBindingReader _reader;
        PanelBindingWriter _writer{_reader};
        /// Capacity survives frames: the text of a bound value, of a cell's style and of a button cell, and of a label
        String _scratch;
        /// The text of a word term; apart from `_scratch`, which a cell or a child may still view while a condition is read
        String _conditionScratch;
        String _styleScratch;
        String _cellScratch;
        String _label;
        /// The chord of the menu item being drawn, copied so `MenuItem` gets a C string whatever the provider returns
        String _chordScratch;
        /// What a combo shows closed; `BeginCombo` wants it as a C string
        String _preview;
        /// A combo's `previewBind` text, copied for `BeginCombo`
        String _boundPreview;
        /// The bound text of the tooltip being shown; apart from the others, which the hovered control may still view
        String _tooltipScratch;
        /// A tooltip and its note as one text
        String _tooltipWithNote;
        /// What the text field being drawn edits; one field is drawn at a time
        char _inputBuffer[kInputBufferSize] = {};
        /// The binds written from outside since the last Draw, each once
        Vector<String> _outsideWrites;
        /// The typed number being edited: ImGui reports the value only on the frames the text changed, and it is written when the field is left, so the last value is kept
        /// here under the field's id until then. One field is active at a time
        ImGuiID _typedId = 0;
        double _typedValue = 0.0;
        ImGuiPropertyVisitor _inspector;
        SingleFieldVisitor _single;
        /// Valid only inside `Draw`
        const PanelDataSources* _sources = nullptr;
        PanelDrawResult* _result = nullptr;
        PanelSlots* _slots = nullptr;
        PanelChordText* _chords = nullptr;
        /// Whether the walk is inside a dropdown's popup, the one place a button's `closePopup` closes; a file with issues may put one elsewhere
        bool _inDropdown = false;
    };

}  // namespace BECore
