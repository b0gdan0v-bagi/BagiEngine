#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <BECore/Widgets/PanelAssets/PanelAsset.h>
#include <BECore/Widgets/PanelAssets/PanelBinding.h>
#include <BECore/Widgets/PanelAssets/PanelBindingReader.h>
#include <BECore/Widgets/PanelAssets/PanelBindingWriter.h>
#include <BECore/Widgets/PanelAssets/PanelCondition.h>
#include <BECore/Widgets/PanelAssets/PanelDataSources.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    /// What a control of a panel asset is to a caller that has no ImGui: the kind of value it holds and whether it can be written
    CORE_ENUM(PanelControlKind, uint8_t,
              Text,     // `PanelInput`: a `String` field
              Bool,     // `PanelCheckbox`: a bool field
              Number,   // `PanelNumber`: any number field
              Choice,   // `PanelCombo` (an enum, or a list of rows) and the `PanelRadio`s of one binding
              Table,    // `PanelTable`: the rows of a list, read only
              Readout,  // `PanelText`, `PanelField` and `PanelProgress`: a value the panel shows and no control sets
              State)    // a binding that a `visible`, `enableWhen` or popup `open` of the asset reads (`strings.dirty`): what the panel's buttons and sections depend on, read only

    /// One `visible` or `enableWhen` text of the element or of an ancestor, parsed once. A text that does not parse counts as @ref whenUnreadable, as it does when drawn
    struct PanelChainTerm {
        String text;
        PanelCondition condition;
        bool parsed = false;
        /// What an unreadable term counts as: true for `visible` and `enableWhen`, false for the `open` of a popup
        bool whenUnreadable = true;
    };

    /// One radio of a group: the literal it writes, the condition it is selected by and the conditions of the radio itself
    struct PanelChoiceValue {
        String literal;
        PanelConditionTerm term;
        PanelCondition match;
        Vector<PanelChainTerm> visibleChain;
        Vector<PanelChainTerm> enableChain;
    };

    /// A column of a table that shows a value of its row: @p field is a path relative to the row (empty for a list of scalars)
    struct PanelColumnRef {
        String id;
        String field;
    };

    /// A control or a read-out the asset names, with everything a caller needs to read it and to know whether a person could use it now
    struct PanelControlInfo {
        String id;
        PanelControlKind kind = PanelControlKind::Readout;
        /// The text the asset uses, `source.path`
        String bindText;
        PanelBinding bind;
        /// The element's `text`, `hint` or `label`, else its id
        String label;
        String tooltip;
        /// The command an Enter (`submitCommand`) or a release after an edit (`commitCommand`) runs
        String submitCommand;
        String commitCommand;
        /// The bounds of a number; unbounded unless `min` < `max`
        double min = 0.0;
        double max = 0.0;
        /// A text input's `lines`: more than 0 is multiline
        uint32_t lines = 0;
        /// A combo over the rows of a list: `items` names the list, the fields are paths relative to a row
        bool hasItems = false;
        PanelBinding items;
        String itemField;
        String separatorField;
        String enableField;
        /// The radios of a group on this binding, in tree order; empty for every other control. A group has no chains of its own: each radio carries its own
        Vector<PanelChoiceValue> values;
        Vector<PanelChainTerm> visibleChain;
        Vector<PanelChainTerm> enableChain;
        /// A table's columns that show a value
        Vector<PanelColumnRef> columns;
    };

    /**
     * @brief The controls and read-outs an asset names, in tree order
     *
     * Walks the tree as the loader's validator does (a null child is skipped, the depth and the element count stop at `PanelAssetLimits`), so a
     * hostile asset costs a bounded walk. A binding that does not parse leaves its element out. The radios that bind one field are one `Choice`
     * at the place of the first. The bindings of the asset's conditions follow the controls, each once, as `State`. Nothing here reads a source: the infos hold the
     * asset's own texts.
     */
    [[nodiscard]] Vector<PanelControlInfo> CollectPanelControls(const PanelAsset& asset);

    /// Whether @p asset has something a click of which runs @p commandId, shown and enabled or not (`PanelControlSurface::CanPress` asks that)
    [[nodiscard]] bool HasPressFor(const PanelAsset& asset, StringView commandId);

    CORE_ENUM(PanelValueKind, uint8_t, None, Text, Bool, Number, Rows)

    /// A value read from a control or given to write: a text, a bool, a number, or the rows of a table (read only)
    struct PanelValue {
        PanelValueKind kind = PanelValueKind::None;
        /// The status of the read that made it; anything but `Ok` leaves `kind` at `None`
        PanelReadStatus status = PanelReadStatus::Ok;
        String text;
        bool flag = false;
        double number = 0.0;
        /// A number held by an integer field
        bool integer = false;
        /// The rows of a table, the columns of `PanelControlInfo::columns` in order, at most the cap given; `count` is how many the list has
        Vector<Vector<String>> rows;
        size_t count = 0;

        [[nodiscard]] static PanelValue OfText(StringView value) {
            PanelValue result;
            result.kind = PanelValueKind::Text;
            result.text = String(value);
            return result;
        }
        [[nodiscard]] static PanelValue OfBool(bool value) {
            PanelValue result;
            result.kind = PanelValueKind::Bool;
            result.flag = value;
            return result;
        }
        [[nodiscard]] static PanelValue OfNumber(double value) {
            PanelValue result;
            result.kind = PanelValueKind::Number;
            result.number = value;
            return result;
        }
    };

    /// Why a write was refused; the order is the order the checks run in
    CORE_ENUM(PanelWriteStatus, uint8_t, Ok,
              NotWritable,  // a read-out, a table or a state
              NotShown,     // a `visible` condition of the element or an ancestor reads false, or a popup above it is closed
              NotEnabled,   // an `enableWhen` of the element, or of a dropdown or a menu above it, reads false
              WrongType,    // the value is not of the kind the control holds, or the field refuses the kind (a `PoolString`, a const source)
              BadValue,     // NaN, a name the enum lacks, a row that is no choice, a text the control cannot hold
              Unreadable)   // the source or the path gives no field (see `PanelWriteResult::read`)

    struct PanelWriteResult {
        PanelWriteStatus status = PanelWriteStatus::Ok;
        /// With `Unreadable`, the reader's reason
        PanelReadStatus read = PanelReadStatus::Ok;

        [[nodiscard]] bool Ok() const {
            return status == PanelWriteStatus::Ok;
        }
    };

    /// The longest text a single control takes: what the interpreter's input buffer holds
    inline constexpr size_t kPanelInputMaxBytes = 2047;

    /**
     * @brief Reads and writes the controls of a panel as a person's would, with no ImGui
     *
     * The write repeats the rules the interpreter's controls apply before they reach `PanelBindingWriter`, because the writer alone clamps to the
     * field's type, not to the asset: a number is clamped to `min` / `max` when `min` < `max`; a radio writes its literal (a number as a number, a
     * word as the index of the enum name); a combo over an enum takes a name, a combo over rows writes the row's index when the field is a number
     * and the row's text when it is a text, and never a separator or a disabled row. A write checks `visible` and `enableWhen` first, emits no
     * command and interns nothing. A **choice** is always read and written as text (a radio's literal, an enum's name, a row's text).
     * Main thread only; it holds a reader of its own, so its paths are compiled once.
     */
    class PanelControlSurface {
    public:
        PanelControlSurface() : _writer(_reader) {}

        /// False when a `visible` term (or a closed popup above) reads false; @p blockedBy views the text of the first term that did, valid as long as @p info
        [[nodiscard]] bool IsShown(const PanelControlInfo& info, const PanelDataSources& sources, StringView* blockedBy = nullptr);

        /// False when an `enableWhen` term reads false. A radio group is enabled while any of its radios is
        [[nodiscard]] bool IsEnabled(const PanelControlInfo& info, const PanelDataSources& sources, StringView* blockedBy = nullptr);

        /// The value now: a text, a bool, a number, a choice as text, or at most @p maxRows rows of a table. Any status but `Ok` is in `status`
        [[nodiscard]] PanelValue Read(const PanelControlInfo& info, const PanelDataSources& sources, size_t maxRows = kDefaultMaxRows);

        /// The choices of a `Choice` as text (a radio's literals, an enum's names, the rows of a list that are no separator and not disabled), at most @p cap of them into @p out; returns how many
        /// there are
        size_t Choices(const PanelControlInfo& info, const PanelDataSources& sources, size_t cap, Vector<String>& out);

        [[nodiscard]] PanelWriteResult Write(const PanelControlInfo& info, const PanelDataSources& sources, const PanelValue& value);

        /**
         * @brief Whether a click on something @p asset draws now would run @p commandId
         *
         * A button, a menu item or a button or selectable cell of a table whose `command` it is, with every `visible` and `enableWhen` of it and above it true and
         * every popup above it open; what a dropdown or a menu holds counts as reachable. An `openCommand`, `closeCommand`, `submitCommand` or `commitCommand` is no
         * press. The rows of a table are not read.
         */
        [[nodiscard]] bool CanPress(const PanelAsset& asset, const PanelDataSources& sources, StringView commandId);

        static constexpr size_t kDefaultMaxRows = 50;

    private:
        [[nodiscard]] bool Holds(const Vector<PanelChainTerm>& chain, const PanelDataSources& sources, StringView* blockedBy);
        [[nodiscard]] PanelValue ReadChoice(const PanelControlInfo& info, const PanelDataSources& sources);
        [[nodiscard]] PanelValue ReadRows(const PanelControlInfo& info, const PanelDataSources& sources, size_t maxRows);
        [[nodiscard]] PanelWriteResult WriteChoice(const PanelControlInfo& info, const PanelDataSources& sources, StringView text);
        [[nodiscard]] PanelWriteResult WriteRadio(const PanelControlInfo& info, const PanelDataSources& sources, StringView text);
        [[nodiscard]] PanelWriteResult WriteEnumName(const PanelControlInfo& info, const PanelDataSources& sources, StringView name);
        [[nodiscard]] PanelWriteResult WriteListRow(const PanelControlInfo& info, const PanelDataSources& sources, StringView text);
        [[nodiscard]] bool RowFlag(const PanelControlInfo& info, const PanelDataSources& sources, size_t row, StringView field, bool whenUnreadable);
        [[nodiscard]] static PanelWriteResult Result(PanelReadStatus status);

        PanelBindingReader _reader;
        PanelBindingWriter _writer;
        String _scratch;
    };

}  // namespace BECore
