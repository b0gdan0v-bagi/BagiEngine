#include "PanelInterpreter.h"

#include <BECore/Reflection/TypedRef.h>
#include <BECore/Widgets/PanelAssets/PanelAssetLimits.h>
#include <BECore/Widgets/PanelAssets/PanelElements.h>
#include <Widgets/EditorLayout/EditorBack.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/EditorControls.h>
#include <Widgets/EditorLayout/EditorHost.h>
#include <Widgets/EditorLayout/EditorLayoutKind.h>
#include <Widgets/EditorLayout/IconTable.h>
#include <Widgets/EditorLayout/PhoneWindowPlacement.h>
#include <Widgets/Feedback/TouchFlashDraw.h>
#include <Widgets/ImGuiFonts.h>
#include <Widgets/ImGuiTheme.h>
#include <Widgets/PanelAssets/PanelDrawSupport.h>
#include <imgui.h>
#include <imgui_internal.h>

namespace BECore {

    using namespace PanelDraw;

    namespace {

        constexpr const char* kSelectableSuffix = "##select";
        /// Between a number and its `unit`, as the hand-written sliders put it
        constexpr const char* kUnitGap = " ";
        /// What a `%` of a unit becomes in a format, so it prints itself
        constexpr const char* kLiteralPercent = "%%";
        /// The popup of a dropdown, under the element's own id
        constexpr const char* kDropdownPopup = "##dropdown";
        /// Where a wrapped text of a dropdown breaks, in font sizes; a narrower screen breaks it earlier
        constexpr float kDropdownWrapInEm = 24.0f;
        constexpr const char* kTooLongToEdit = "Too long to edit here";

        /// How the text of a binding is parsed: the forms differ in what they accept
        CORE_ENUM(BindingForm, uint8_t, Field, Object)

        PreparedBinding PrepareBinding(StringView text, BindingForm form) {
            PreparedBinding prepared;
            if (text.empty()) {
                return prepared;
            }
            decltype(ParseBinding(text)) parsed;
            switch (form) {
                case BindingForm::Field:
                    parsed = ParseBinding(text);
                    break;
                case BindingForm::Object:
                    parsed = ParseObjectBinding(text);
                    break;
            }
            if (parsed.has_value()) {
                prepared.state = PreparedBindingState::Ok;
                prepared.binding = std::move(*parsed);
            } else {
                prepared.state = PreparedBindingState::Bad;
            }
            return prepared;
        }

        /// A radio's `bind == value` as a condition of one term, so the frame compares as a condition does; `Bad` when either text does not parse
        PreparedCondition PrepareRadioMatch(const PreparedBinding& bind, StringView value) {
            PreparedCondition prepared;
            if (bind.state != PreparedBindingState::Ok) {
                prepared.state = bind.state;
                return prepared;
            }
            PanelConditionTerm term;
            term.binding = bind.binding;
            term.compare = PanelCompare::Equal;
            if (!ParsePanelConditionLiteral(value, term).has_value()) {
                prepared.state = PreparedBindingState::Bad;
                return prepared;
            }
            prepared.state = PreparedBindingState::Ok;
            prepared.condition.alternatives.emplace_back().push_back(std::move(term));
            return prepared;
        }

        PreparedCondition PrepareCondition(StringView text) {
            PreparedCondition prepared;
            if (text.empty()) {
                return prepared;
            }
            auto parsed = ParsePanelCondition(text);
            if (parsed.has_value()) {
                prepared.state = PreparedBindingState::Ok;
                prepared.condition = std::move(*parsed);
            } else {
                prepared.state = PreparedBindingState::Bad;
            }
            return prepared;
        }

        /// Whether the children of a row end with its overflow dropdown; a file with issues that also gives the row a spacer or a popup is drawn as a plain row
        bool IsOverflowRow(const Vector<PreparedElement>& children) {
            if (children.empty() || children.back().kind != PreparedKind::Dropdown || !children.back().element->Cast<PanelDropdown>()->overflow) {
                return false;
            }
            return eastl::none_of(children.begin(), children.end(), [](const PreparedElement& child) { return child.kind == PreparedKind::Spacer || child.kind == PreparedKind::Popup; });
        }

        /// The command of a control that is nothing but that command; empty for every other kind
        StringView CommandOf(PreparedKind kind, const PanelElement& element) {
            switch (kind) {
                case PreparedKind::Button:
                    return element.Cast<PanelButton>()->command;
                case PreparedKind::MenuItem:
                    return element.Cast<PanelMenuItem>()->command;
                case PreparedKind::MenuItems:
                    return element.Cast<PanelMenuItems>()->command;
                default:
                    return {};
            }
        }

        const char* GlyphOf(StringView icon) {
            return icon.empty() ? nullptr : FindIcon(icon);
        }

        /// The hint of an input: its text, after the glyph of its icon when it has one
        String HintOf(const char* glyph, StringView hint) {
            String text;
            if (glyph != nullptr) {
                text.append(glyph);
                if (!hint.empty()) {
                    text.append(kGlyphGap);
                }
            }
            text.append(hint.data(), hint.size());
            return text;
        }

        /// How many bytes of @p text fit in @p capacity without cutting a UTF-8 sequence in half
        size_t FittingBytes(StringView text, size_t capacity) {
            if (text.size() <= capacity) {
                return text.size();
            }
            size_t size = capacity;
            // A byte of the form 10xxxxxx continues the sequence before it
            while (size > 0 && (static_cast<uint8_t>(text[size]) & 0xC0) == 0x80) {
                --size;
            }
            return size;
        }

        void TextOf(StringView text) {
            ImGui::TextUnformatted(text.data(), text.data() + text.size());
        }

        /// A number's `unit` after the value as a literal: a `%` is doubled, so a file never adds a conversion of its own
        void AppendUnit(String& format, StringView unit) {
            if (unit.empty()) {
                return;
            }
            format.append(kUnitGap);
            for (const char c : unit) {
                if (c == '%') {
                    format.append(kLiteralPercent);
                } else {
                    format.push_back(c);
                }
            }
        }

        /// The formats of a number for a float and for an integer field, made from `decimals` and `unit`; both stay empty (ImGui's default) when the number has neither
        void PrepareNumberFormats(const PanelNumber& number, PreparedElement& prepared) {
            if (number.decimals == 0 && number.unit.empty()) {
                return;
            }
            // A file with issues is still drawn, so a count past the limit is held to it here too
            prepared.format = Format("%.{}f", eastl::min(number.decimals, PanelAssetLimits::kMaxNumberDecimals));
            AppendUnit(prepared.format, number.unit);
            // The integer form is over `ImGuiDataType_S64`, which wants the 64-bit conversion
            prepared.integerFormat.assign("%" IM_PRId64);
            AppendUnit(prepared.integerFormat, number.unit);
        }

        /// Whether the last item is hovered for a tooltip, also while it is disabled (`ItemTooltip`'s test)
        bool TooltipHovered() {
            return ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_AllowWhenDisabled);
        }

        void ShowTooltip(StringView text) {
            if (!text.empty()) {
                ImGui::SetTooltip("%.*s", static_cast<int>(text.size()), text.data());
            }
        }

        /// Whether a popup opened from the window being drawn into is open: a dropdown of it, or a combo's list
        bool PopupOpenFromWindow() {
            const ImGuiContext& context = *ImGui::GetCurrentContext();
            const int level = context.BeginPopupStack.Size;
            if (level >= context.OpenPopupStack.Size) {
                return false;
            }
            const ImGuiWindow* popup = context.OpenPopupStack[level].Window;
            return popup != nullptr && popup->ParentWindow == context.CurrentWindow;
        }

        /// Moves the popup being drawn inside the work area: a paged layout has one window, so what sticks out of it is out of reach. A popup is placed under its button, where ImGui
        /// does not clamp it
        void KeepPopupInWorkArea() {
            if (!IsPagedLayout(GetActiveEditorLayout())) {
                return;
            }
            const ImGuiViewport& viewport = *ImGui::GetMainViewport();
            const ImVec2 position = ImGui::GetWindowPos();
            const ImVec2 size = ImGui::GetWindowSize();
            const float x = eastl::max(viewport.WorkPos.x, eastl::min(position.x, viewport.WorkPos.x + viewport.WorkSize.x - size.x));
            const float y = eastl::max(viewport.WorkPos.y, eastl::min(position.y, viewport.WorkPos.y + viewport.WorkSize.y - size.y));
            if (x != position.x || y != position.y) {
                ImGui::SetWindowPos(ImVec2(x, y));
            }
        }

        /// An id of the walk: `PushID` of a text or an index, popped when the scope ends
        class ScopedId {
        public:
            explicit ScopedId(const char* text) {
                ImGui::PushID(text);
            }
            explicit ScopedId(int index) {
                ImGui::PushID(index);
            }
            ~ScopedId() {
                ImGui::PopID();
            }
            ScopedId(const ScopedId&) = delete;
            ScopedId& operator=(const ScopedId&) = delete;
        };

        /// Whether the window being drawn into can hold a menu or an item: the caller's menu bar between `BeginMenuBar` and `EndMenuBar`, or a popup (a menu's own is one)
        bool InMenuHost() {
            const ImGuiWindow* window = ImGui::GetCurrentWindow();
            return window->DC.MenuBarAppending || (window->Flags & ImGuiWindowFlags_Popup) != 0;
        }

        PreparedKind KindOf(const PanelElement& element) {
            if (element.Is<PanelSection>()) {
                return PreparedKind::Section;
            }
            if (element.Is<PanelRow>()) {
                return PreparedKind::Row;
            }
            if (element.Is<PanelText>()) {
                return PreparedKind::Text;
            }
            if (element.Is<PanelField>()) {
                return PreparedKind::Field;
            }
            if (element.Is<PanelFields>()) {
                return PreparedKind::Fields;
            }
            if (element.Is<PanelInput>()) {
                return PreparedKind::Input;
            }
            if (element.Is<PanelCheckbox>()) {
                return PreparedKind::Checkbox;
            }
            if (element.Is<PanelCombo>()) {
                return PreparedKind::Combo;
            }
            if (element.Is<PanelNumber>()) {
                return PreparedKind::Number;
            }
            if (element.Is<PanelButton>()) {
                return PreparedKind::Button;
            }
            if (element.Is<PanelTable>()) {
                return PreparedKind::Table;
            }
            if (element.Is<PanelSeparator>()) {
                return PreparedKind::Separator;
            }
            if (element.Is<PanelEmptyState>()) {
                return PreparedKind::EmptyState;
            }
            if (element.Is<PanelSlot>()) {
                return PreparedKind::Slot;
            }
            if (element.Is<PanelChild>()) {
                return PreparedKind::Child;
            }
            if (element.Is<PanelPopup>()) {
                return PreparedKind::Popup;
            }
            if (element.Is<PanelTabs>()) {
                return PreparedKind::Tabs;
            }
            if (element.Is<PanelTab>()) {
                return PreparedKind::Tab;
            }
            if (element.Is<PanelMenu>()) {
                return PreparedKind::Menu;
            }
            if (element.Is<PanelMenuItem>()) {
                return PreparedKind::MenuItem;
            }
            if (element.Is<PanelMenuItems>()) {
                return PreparedKind::MenuItems;
            }
            if (element.Is<PanelDropdown>()) {
                return PreparedKind::Dropdown;
            }
            if (element.Is<PanelRadio>()) {
                return PreparedKind::Radio;
            }
            if (element.Is<PanelProgress>()) {
                return PreparedKind::Progress;
            }
            if (element.Is<PanelSpacer>()) {
                return PreparedKind::Spacer;
            }
            return PreparedKind::Unknown;
        }

        /// Dear ImGui keeps the zero widths of a table it has just made and divides them by their sum: the weights, and from them the size of the
        /// window's content, are NaN for a frame. Here the columns of a new table are measured in their first frame, as in every other
        void MeasureNewTable(ImGuiTable& table) {
            if (!table.IsInitializing) {
                return;
            }
            for (ImGuiTableColumn& column : table.Columns) {
                if (column.WidthAuto <= 0.0f) {
                    column.IsPreserveWidthAuto = false;
                }
            }
        }

        /// The preparation of a control: what it writes or clicks, and when it takes input
        void PrepareControl(const IntrusivePtr<PanelElement>& element, PreparedElement& prepared) {
            switch (prepared.kind) {
                case PreparedKind::MenuItem: {
                    const PanelMenuItem& item = *element->Cast<PanelMenuItem>();
                    prepared.enableWhen = PrepareCondition(item.enableWhen);
                    prepared.glyph = GlyphOf(item.icon);
                    break;
                }
                case PreparedKind::MenuItems:
                    prepared.bind = PrepareBinding(element->Cast<PanelMenuItems>()->source, BindingForm::Field);
                    prepared.glyph = GlyphOf(element->Cast<PanelMenuItems>()->icon);
                    break;
                case PreparedKind::Input: {
                    const PanelInput& input = *element->Cast<PanelInput>();
                    prepared.bind = PrepareBinding(input.bind, BindingForm::Field);
                    prepared.glyph = GlyphOf(input.icon);
                    prepared.hint = HintOf(prepared.glyph, input.hint);
                    prepared.enableWhen = PrepareCondition(input.enableWhen);
                    break;
                }
                case PreparedKind::Checkbox: {
                    const PanelCheckbox& checkbox = *element->Cast<PanelCheckbox>();
                    prepared.bind = PrepareBinding(checkbox.bind, BindingForm::Field);
                    prepared.label = PrepareBinding(checkbox.labelBind, BindingForm::Field);
                    prepared.enableWhen = PrepareCondition(checkbox.enableWhen);
                    prepared.glyph = GlyphOf(checkbox.icon);
                    break;
                }
                case PreparedKind::Combo: {
                    const PanelCombo& combo = *element->Cast<PanelCombo>();
                    prepared.bind = PrepareBinding(combo.bind, BindingForm::Field);
                    prepared.items = PrepareBinding(combo.items, BindingForm::Field);
                    prepared.label = PrepareBinding(combo.previewBind, BindingForm::Field);
                    prepared.enableWhen = PrepareCondition(combo.enableWhen);
                    break;
                }
                case PreparedKind::Number: {
                    const PanelNumber& number = *element->Cast<PanelNumber>();
                    prepared.bind = PrepareBinding(number.bind, BindingForm::Field);
                    prepared.enableWhen = PrepareCondition(number.enableWhen);
                    PrepareNumberFormats(number, prepared);
                    break;
                }
                case PreparedKind::Radio: {
                    const PanelRadio& radio = *element->Cast<PanelRadio>();
                    prepared.bind = PrepareBinding(radio.bind, BindingForm::Field);
                    prepared.match = PrepareRadioMatch(prepared.bind, radio.value);
                    prepared.enableWhen = PrepareCondition(radio.enableWhen);
                    prepared.glyph = GlyphOf(radio.icon);
                    break;
                }
                case PreparedKind::Button: {
                    const PanelButton& button = *element->Cast<PanelButton>();
                    prepared.enableWhen = PrepareCondition(button.enableWhen);
                    prepared.fillWhen = PrepareCondition(button.fillWhen);
                    prepared.glyph = GlyphOf(button.icon);
                    prepared.label = PrepareBinding(button.textBind, BindingForm::Field);
                    break;
                }
                default:
                    break;
            }
        }

        /// The preparation of an element that only shows what its source holds
        void PrepareData(const IntrusivePtr<PanelElement>& element, PreparedElement& prepared) {
            switch (prepared.kind) {
                case PreparedKind::Progress: {
                    const PanelProgress& progress = *element->Cast<PanelProgress>();
                    prepared.bind = PrepareBinding(progress.bind, BindingForm::Field);
                    prepared.label = PrepareBinding(progress.textBind, BindingForm::Field);
                    break;
                }
                case PreparedKind::Text:
                    prepared.bind = PrepareBinding(element->Cast<PanelText>()->bind, BindingForm::Field);
                    prepared.glyph = GlyphOf(element->Cast<PanelText>()->icon);
                    break;
                case PreparedKind::Field:
                    prepared.bind = PrepareBinding(element->Cast<PanelField>()->bind, BindingForm::Field);
                    break;
                case PreparedKind::Fields:
                    prepared.bind = PrepareBinding(element->Cast<PanelFields>()->bind, BindingForm::Object);
                    break;
                case PreparedKind::Table: {
                    const PanelTable& table = *element->Cast<PanelTable>();
                    prepared.bind = PrepareBinding(table.source, BindingForm::Field);
                    prepared.columns.reserve(table.columns.size());
                    for (const PanelColumn& column : table.columns) {
                        // As an element of a command the host does not offer; a cell of another type shows its text all the same
                        if (column.type == PanelColumnType::Button && !IsEditorCommandAvailable(column.command)) {
                            continue;
                        }
                        const char* glyph = GlyphOf(column.icon);
                        prepared.columns.push_back(PreparedColumn{&column, glyph, HintOf(glyph, column.hint)});
                    }
                    break;
                }
                case PreparedKind::EmptyState:
                    prepared.glyph = GlyphOf(element->Cast<PanelEmptyState>()->icon);
                    break;
                default:
                    break;
            }
        }

    }  // namespace

    bool PanelInterpreter::CanDraw(const PanelElement& element) {
        const PreparedKind kind = KindOf(element);
        return kind != PreparedKind::Unknown;
    }

    PanelInterpreter::PanelInterpreter() : _single(_inspector, StringView{}) {}

    void PanelInterpreter::Prepare(IntrusivePtr<PanelAsset> asset) {
        _asset = std::move(asset);
        _elements.clear();
        _popups.clear();
        if (_asset) {
            PrepareElements(_asset->elements, _elements);
        }
    }

    void PanelInterpreter::PrepareCategoryRows(const String& categoryName, Vector<uint32_t>& out) {
        if (categoryName.empty()) {
            return;
        }
        const Optional<EditorCommandCategory> category = FindEditorCommandCategory(categoryName);
        if (!category) {
            return;
        }
        const Span<const EditorCommand> commands = GetEditorCommands();
        for (size_t index = 0; index < commands.size(); ++index) {
            const EditorCommand& command = commands[index];
            if (command.inMenu && command.category == *category && IsEditorCommandAvailable(command.id.ToStringView())) {
                out.push_back(static_cast<uint32_t>(index));
            }
        }
    }

    void PanelInterpreter::PrepareElements(const Vector<IntrusivePtr<PanelElement>>& elements, Vector<PreparedElement>& out) {
        out.reserve(elements.size());
        for (const IntrusivePtr<PanelElement>& element : elements) {
            if (!element) {
                continue;
            }
            PrepareElement(element, out.emplace_back());
        }
    }

    void PanelInterpreter::PrepareElement(const IntrusivePtr<PanelElement>& element, PreparedElement& prepared) {
        prepared.element = element.Get();
        prepared.kind = KindOf(*element);
        prepared.offered = IsEditorCommandAvailable(CommandOf(prepared.kind, *element));
        prepared.visible = PrepareCondition(element->visible);
        prepared.tooltip = PrepareBinding(element->tooltipBind, BindingForm::Field);
        switch (prepared.kind) {
            case PreparedKind::Section:
            case PreparedKind::Row:
            case PreparedKind::Child:
            case PreparedKind::Tabs:
            case PreparedKind::Tab:
            case PreparedKind::Menu:
            case PreparedKind::Popup:
            case PreparedKind::Dropdown:
                PrepareContainer(element, prepared);
                break;
            case PreparedKind::MenuItem:
            case PreparedKind::MenuItems:
            case PreparedKind::Input:
            case PreparedKind::Checkbox:
            case PreparedKind::Combo:
            case PreparedKind::Number:
            case PreparedKind::Radio:
            case PreparedKind::Button:
                PrepareControl(element, prepared);
                break;
            case PreparedKind::Progress:
            case PreparedKind::Text:
            case PreparedKind::Field:
            case PreparedKind::Fields:
            case PreparedKind::Table:
            case PreparedKind::EmptyState:
                PrepareData(element, prepared);
                break;
            default:
                break;
        }
    }

    void PanelInterpreter::PrepareContainer(const IntrusivePtr<PanelElement>& element, PreparedElement& prepared) {
        switch (prepared.kind) {
            case PreparedKind::Section: {
                const PanelSection& section = *element->Cast<PanelSection>();
                prepared.bind = PrepareBinding(section.openBind, BindingForm::Field);
                prepared.glyph = GlyphOf(section.icon);
                PrepareElements(element->elements, prepared.children);
                break;
            }
            case PreparedKind::Row:
                PrepareElements(element->elements, prepared.children);
                prepared.overflows = IsOverflowRow(prepared.children);
                break;
            case PreparedKind::Child:
            case PreparedKind::Tabs:
                PrepareElements(element->elements, prepared.children);
                break;
            case PreparedKind::Tab:
                prepared.glyph = GlyphOf(element->Cast<PanelTab>()->icon);
                prepared.bind = PrepareBinding(element->Cast<PanelTab>()->selectedBind, BindingForm::Field);
                prepared.request = PrepareBinding(element->Cast<PanelTab>()->selectRequestBind, BindingForm::Field);
                PrepareElements(element->elements, prepared.children);
                break;
            case PreparedKind::Menu:
                prepared.enableWhen = PrepareCondition(element->Cast<PanelMenu>()->enableWhen);
                PrepareCategoryRows(element->Cast<PanelMenu>()->category, prepared.categoryRows);
                PrepareElements(element->elements, prepared.children);
                break;
            case PreparedKind::Popup:
                prepared.open = PrepareCondition(element->Cast<PanelPopup>()->open);
                _popups.push_back(&prepared);
                PrepareElements(element->elements, prepared.children);
                break;
            case PreparedKind::Dropdown: {
                const PanelDropdown& dropdown = *element->Cast<PanelDropdown>();
                prepared.enableWhen = PrepareCondition(dropdown.enableWhen);
                prepared.glyph = GlyphOf(dropdown.icon);
                prepared.label = PrepareBinding(dropdown.textBind, BindingForm::Field);
                prepared.request = PrepareBinding(dropdown.openRequestBind, BindingForm::Field);
                PrepareElements(element->elements, prepared.children);
                break;
            }
            default:
                break;
        }
    }

    void PanelInterpreter::Draw(const PanelDataSources& sources, PanelDrawResult& result, PanelSlots* slots) {
        result.Clear();
        if (!_asset) {
            return;
        }
        _sources = &sources;
        _result = &result;
        _slots = slots != nullptr ? slots : (PanelSlots::IsInstanceCreated() ? &PanelSlots::GetInstance() : nullptr);
        DrawElements(_elements);
        CloseUnreachedPopups();
        _outsideWrites.clear();
        _sources = nullptr;
        _result = nullptr;
        _slots = nullptr;
    }

    void PanelInterpreter::NoteOutsideWrite(StringView bind) {
        // A panel whose window is not drawn keeps its notes, so a bind is kept once
        if (eastl::find(_outsideWrites.begin(), _outsideWrites.end(), bind) == _outsideWrites.end()) {
            _outsideWrites.emplace_back(bind.data(), bind.size());
        }
    }

    void PanelInterpreter::DrawElements(Span<const PreparedElement> elements) {
        for (const PreparedElement& prepared : elements) {
            if (IsVisible(prepared)) {
                DrawElement(prepared);
            }
        }
    }

    bool PanelInterpreter::ReadCondition(const PreparedCondition& condition, bool whenUnreadable) {
        switch (condition.state) {
            case PreparedBindingState::Empty:
                return true;
            case PreparedBindingState::Bad:
                return whenUnreadable;
            default:
                return EvaluatePanelCondition(_reader, *_sources, condition.condition, whenUnreadable, _conditionScratch);
        }
    }

    bool PanelInterpreter::IsVisible(const PreparedElement& prepared) {
        return prepared.offered && ReadCondition(prepared.visible);
    }

    void PanelInterpreter::NoteClick(StringView command, StringView argument) {
        _result->clicked = true;
        _result->command.assign(command.data(), command.size());
        _result->argument.assign(argument.data(), argument.size());
    }

    void PanelInterpreter::ElementTooltip(const PreparedElement& prepared, StringView note) {
        if (!TooltipHovered()) {
            return;
        }
        StringView text = prepared.element->tooltip;
        StringView bound;
        if (prepared.tooltip.state == PreparedBindingState::Ok && _reader.ReadText(*_sources, prepared.tooltip.binding, _tooltipScratch, bound) == PanelReadStatus::Ok) {
            text = bound;
        }
        if (!note.empty()) {
            _tooltipWithNote.assign(text.data(), text.size());
            if (!_tooltipWithNote.empty()) {
                _tooltipWithNote.push_back('\n');
            }
            _tooltipWithNote.append(note.data(), note.size());
            text = _tooltipWithNote;
        }
        ShowTooltip(text);
    }

    void PanelInterpreter::RowTooltip(StringView literal, const PanelBinding& list, size_t row, StringView path) {
        if (!TooltipHovered()) {
            return;
        }
        StringView text = literal;
        StringView bound;
        if (!path.empty() && _reader.ReadRowText(*_sources, list, row, path, _tooltipScratch, bound) == PanelReadStatus::Ok) {
            text = bound;
        }
        ShowTooltip(text);
    }

    void PanelInterpreter::DrawElement(const PreparedElement& prepared) {
        const PanelElement& element = *prepared.element;
        const ScopedId id(element.id.c_str());
        switch (prepared.kind) {
            case PreparedKind::Section:
                DrawSection(prepared);
                break;
            case PreparedKind::Row:
                DrawRow(prepared);
                break;
            case PreparedKind::Text:
                DrawTextLine(prepared);
                break;
            case PreparedKind::Field:
                DrawField(prepared, false);
                break;
            case PreparedKind::Fields:
                DrawField(prepared, true);
                break;
            case PreparedKind::Input:
                DrawInput(prepared);
                break;
            case PreparedKind::Checkbox:
                DrawCheckbox(prepared);
                break;
            case PreparedKind::Radio:
                DrawRadio(prepared);
                break;
            case PreparedKind::Combo:
                DrawCombo(prepared);
                break;
            case PreparedKind::Number:
                DrawNumber(prepared);
                break;
            case PreparedKind::Button:
                DrawButton(prepared);
                break;
            case PreparedKind::Table:
                DrawTable(prepared);
                break;
            case PreparedKind::Separator: {
                const String& title = element.Cast<PanelSeparator>()->title;
                if (title.empty()) {
                    ImGui::Separator();
                } else {
                    SectionTitle(title.c_str());
                }
                break;
            }
            case PreparedKind::EmptyState:
                EmptyState(prepared.glyph != nullptr ? prepared.glyph : "", element.Cast<PanelEmptyState>()->text.c_str());
                break;
            case PreparedKind::Slot:
                DrawSlot(prepared);
                break;
            case PreparedKind::Child:
                DrawChild(prepared);
                break;
            case PreparedKind::Popup:
                DrawPopup(prepared);
                break;
            case PreparedKind::Dropdown:
                DrawDropdown(prepared, {});
                break;
            case PreparedKind::Progress:
                DrawProgress(prepared);
                break;
            case PreparedKind::Tabs:
                DrawTabs(prepared);
                break;
            case PreparedKind::Menu:
                DrawMenu(prepared);
                break;
            case PreparedKind::MenuItem:
                DrawMenuItem(prepared);
                break;
            case PreparedKind::MenuItems:
                DrawMenuItems(prepared);
                break;
            case PreparedKind::Spacer:
                // Its row draws it: one anywhere else (a file with issues) takes no room
                break;
            case PreparedKind::Tab:
                // ImGui draws a tab only inside a bar; the bar draws its own tabs, so this one is outside any
                DrawUnreadable();
                break;
            default:
                // A plain `PanelElement` of an unknown type: shown, so a file that names one is seen
                DrawUnreadable();
                break;
        }
    }

    void PanelInterpreter::DrawSection(const PreparedElement& prepared) {
        const PanelSection& section = *prepared.element->Cast<PanelSection>();
        BuildStableLabel(prepared.glyph, section.title, section.id);
        const ImGuiTreeNodeFlags flags = section.defaultOpen ? ImGuiTreeNodeFlags_DefaultOpen : ImGuiTreeNodeFlags_None;
        const bool tree = section.look == PanelSectionLook::Tree;
        // An open tree node has pushed its id and indents until `TreePop`; a header does neither
        const bool open = tree ? ImGui::TreeNodeEx(_label.c_str(), flags) : SectionHeader(_label.c_str(), flags);
        ElementTooltip(prepared);
        bool held = false;
        if (prepared.bind.state == PreparedBindingState::Ok && _reader.ReadBool(*_sources, prepared.bind.binding, held) == PanelReadStatus::Ok && held != open) {
            static_cast<void>(_writer.WriteBool(*_sources, prepared.bind.binding, open));
        }
        if (!open) {
            return;
        }
        DrawElements(prepared.children);
        if (tree) {
            ImGui::TreePop();
        }
    }

    size_t PanelInterpreter::CountFitting(const PreparedElement& row) {
        const size_t count = row.children.size() - 1;
        const float spacing = ImGui::GetStyle().ItemSpacing.x;
        float room = ImGui::GetContentRegionAvail().x - row.children.back().takenWidth.value_or(ImGui::GetFrameHeight());
        for (size_t i = 0; i < count; ++i) {
            const PreparedElement& child = row.children[i];
            if (!child.takenWidth || !IsVisible(child)) {
                continue;
            }
            room -= *child.takenWidth + spacing;
            if (room < 0.0f) {
                return i;
            }
        }
        return count;
    }

    void PanelInterpreter::DrawOverflowRow(const PreparedElement& prepared) {
        const float fontSize = ImGui::GetFontSize();
        const float frameHeight = ImGui::GetFrameHeight();
        if (prepared.measuredFontSize != fontSize || prepared.measuredFrameHeight != frameHeight) {
            prepared.measuredFontSize = fontSize;
            prepared.measuredFrameHeight = frameHeight;
            for (const PreparedElement& child : prepared.children) {
                child.takenWidth.reset();
            }
        }
        if (!PopupOpenFromWindow()) {
            prepared.fitting = CountFitting(prepared);
        }
        const Span<const PreparedElement> children(prepared.children.data(), prepared.children.size() - 1);
        const size_t fitting = eastl::min(prepared.fitting, children.size());
        bool first = true;
        const auto place = [&](const PreparedElement& child, Span<const PreparedElement> overflowed) {
            if (!first) {
                ImGui::SameLine();
            }
            first = false;
            // A group, so the width is that of everything the child draws
            ImGui::BeginGroup();
            if (child.kind == PreparedKind::Dropdown) {
                const ScopedId id(child.element->id.c_str());
                DrawDropdown(child, overflowed);
            } else {
                DrawElement(child);
            }
            ImGui::EndGroup();
            child.takenWidth = ImGui::GetItemRectSize().x;
        };
        for (const PreparedElement& child : children.first(fitting)) {
            if (IsVisible(child)) {
                place(child, {});
            }
        }
        const PreparedElement& menu = prepared.children.back();
        const Span<const PreparedElement> overflowed = children.subspan(fitting);
        if (IsVisible(menu)) {
            place(menu, overflowed);
        } else {
            // With no menu to hold them the rest stays on the line, cut off as in any row
            for (const PreparedElement& child : overflowed) {
                if (IsVisible(child)) {
                    place(child, {});
                }
            }
        }
    }

    void PanelInterpreter::DrawRow(const PreparedElement& prepared) {
        if (prepared.overflows) {
            DrawOverflowRow(prepared);
            return;
        }
        size_t spacers = 0;
        for (const PreparedElement& child : prepared.children) {
            spacers += child.kind == PreparedKind::Spacer && IsVisible(child) ? 1 : 0;
        }
        // Both use what the children took the frame before, so the first frame draws at the start and a width that changes is followed one frame later
        const bool centred = spacers == 0 && prepared.element->Cast<PanelRow>()->align == PanelRowAlign::Center;
        float spacerWidth = 0.0f;
        if (prepared.rowWidth) {
            const float free = eastl::max(0.0f, ImGui::GetContentRegionAvail().x - *prepared.rowWidth);
            if (centred && *prepared.rowWidth > 0.0f) {
                ImGui::SetCursorPosX(ImGui::GetCursorPosX() + free * 0.5f);
            } else if (spacers > 0) {
                // Whole pixels, so the row never gets wider than the room it has
                spacerWidth = ImTrunc(free / static_cast<float>(spacers));
            }
        }
        const float left = ImGui::GetCursorScreenPos().x;
        bool first = true;
        for (const PreparedElement& child : prepared.children) {
            if (!IsVisible(child)) {
                continue;
            }
            if (!first) {
                ImGui::SameLine();
            }
            first = false;
            if (child.kind == PreparedKind::Spacer) {
                ImGui::Dummy(ImVec2(spacerWidth, 0.0f));
            } else {
                DrawElement(child);
            }
        }
        if (centred || spacers > 0) {
            prepared.rowWidth = first ? 0.0f : ImGui::GetItemRectMax().x - left - spacerWidth * static_cast<float>(spacers);
        }
    }

    void PanelInterpreter::DrawChild(const PreparedElement& prepared) {
        const PanelChild& child = *prepared.element->Cast<PanelChild>();
        const float em = ImGui::GetFontSize();
        _label.assign(kIdSuffix);
        _label.append(child.id);
        const ImGuiChildFlags flags = child.border ? ImGuiChildFlags_Borders | ImGuiChildFlags_AlwaysUseWindowPadding : ImGuiChildFlags_None;
        if (ImGui::BeginChild(_label.c_str(), ImVec2(child.width * em, child.height * em), flags)) {
            DrawElements(prepared.children);
        }
        // Ends the window whether or not it is visible
        ImGui::EndChild();
    }

    void PanelInterpreter::DrawPopup(const PreparedElement& prepared) {
        const PanelPopup& popup = *prepared.element->Cast<PanelPopup>();
        const bool wanted = prepared.open.state != PreparedBindingState::Empty && ReadCondition(prepared.open, false);
        _label.assign(popup.title.c_str(), popup.title.size());
        _label.append(kIdSuffix);
        _label.append(popup.id);
        prepared.popupId = ImGui::GetID(_label.c_str());
        prepared.popupReached = true;
        const bool rising = wanted && !prepared.popupWasWanted;
        prepared.popupWasWanted = wanted;
        if (rising && !ImGui::IsPopupOpen(_label.c_str())) {
            ImGui::OpenPopup(_label.c_str());
        }
        ConstrainNextPopup();
        if (!ImGui::BeginPopupModal(_label.c_str(), nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            return;
        }
        bool open = wanted;
        // ImGui never closes a modal on Esc. With a `closeCommand` the dialog is cancelled by it; the bool stays true until the model clears it, and the popup does not
        // reopen meanwhile because it opens on the rising edge only. With none, Esc and Back do nothing, as in ImGui
        const bool back = TakeBackDismiss();
        if (open && !popup.closeCommand.empty() && (back || (ImGui::IsKeyPressed(ImGuiKey_Escape, false) && ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows)))) {
            NoteClick(popup.closeCommand, StringView{});
            open = false;
        }
        if (!open) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::BeginDisabled(!open);
        DrawElements(prepared.children);
        ImGui::EndDisabled();
        ImGui::EndPopup();
    }

    void PanelInterpreter::CloseUnreachedPopups() {
        const ImGuiContext& context = *ImGui::GetCurrentContext();
        for (const PreparedElement* popup : _popups) {
            if (popup->popupReached) {
                popup->popupReached = false;
                continue;
            }
            if (popup->popupId == 0) {
                continue;
            }
            for (int level = 0; level < context.OpenPopupStack.Size; ++level) {
                if (context.OpenPopupStack[level].PopupId == popup->popupId) {
                    ImGui::ClosePopupToLevel(level, true);
                    break;
                }
            }
            popup->popupId = 0;
            popup->popupWasWanted = false;
        }
    }

    void PanelInterpreter::DrawDropdown(const PreparedElement& prepared, Span<const PreparedElement> overflowed) {
        const PanelDropdown& dropdown = *prepared.element->Cast<PanelDropdown>();
        const bool enabled = ReadCondition(prepared.enableWhen);
        const auto visible = [this](const PreparedElement& child) { return IsVisible(child); };
        const bool moved = eastl::any_of(overflowed.begin(), overflowed.end(), visible);
        // What came from the row has its own conditions, so the button that holds it opens whatever the dropdown's says
        const bool openable = enabled || moved;
        ImGui::BeginDisabled(!openable);
        bool clicked = false;
        if (prepared.label.state != PreparedBindingState::Empty) {
            clicked = DrawBoundLabelButton(prepared, dropdown.text, 0.0f);
        } else if (prepared.glyph != nullptr && dropdown.text.empty()) {
            clicked = IconButton(prepared.glyph, nullptr, dropdown.id.c_str());
        } else {
            _label.clear();
            if (prepared.glyph != nullptr) {
                _label.append(prepared.glyph);
                _label.append(kGlyphGap);
            }
            _label.append(dropdown.text);
            _label.append(kIdSuffix);
            _label.append(dropdown.id);
            clicked = BlendedButton(_label.c_str());
        }
        ElementTooltip(prepared, openable ? StringView{} : StringView(dropdown.disabledTooltip));
        ImGui::EndDisabled();
        const ImVec2 below(ImGui::GetItemRectMin().x, ImGui::GetItemRectMax().y);
        bool requested = false;
        if (prepared.request.state == PreparedBindingState::Ok && _reader.ReadBool(*_sources, prepared.request.binding, requested) == PanelReadStatus::Ok && requested) {
            static_cast<void>(_writer.WriteBool(*_sources, prepared.request.binding, false));
        }
        // A popup that is already open stays: `OpenPopup` over it would start it again
        if (clicked || (requested && !ImGui::IsPopupOpen(kDropdownPopup))) {
            ImGui::OpenPopup(kDropdownPopup);
        }
        // Used only on the frame the popup appears (ImGui clears it while the popup is closed), so it opens under its button
        ImGui::SetNextWindowPos(below, ImGuiCond_Appearing);
        ConstrainNextPopup();
        if (!ImGui::BeginPopup(kDropdownPopup)) {
            return;
        }
        KeepPopupInWorkArea();
        if (prepared.menuOpened.Opened(ImGui::GetFrameCount()) && !dropdown.openCommand.empty()) {
            NoteClick(dropdown.openCommand, StringView{});
        }
        // A dropdown moved here from the row opens its popup inside this one
        const bool wasInDropdown = _inDropdown;
        _inDropdown = true;
        DrawElements(overflowed);
        if (moved && eastl::any_of(prepared.children.begin(), prepared.children.end(), visible)) {
            ImGui::Separator();
        }
        // A condition that turns false while the popup is open disables what it holds, so nothing in it writes
        ImGui::BeginDisabled(!enabled);
        DrawElements(prepared.children);
        ImGui::EndDisabled();
        _inDropdown = wasInDropdown;
        ImGui::EndPopup();
    }

    void PanelInterpreter::DrawProgress(const PreparedElement& prepared) {
        const PanelProgress& progress = *prepared.element->Cast<PanelProgress>();
        double value = 0.0;
        const bool readable = prepared.bind.state == PreparedBindingState::Ok && _reader.ReadNumber(*_sources, prepared.bind.binding, value) == PanelReadStatus::Ok;
        // Written so a NaN is an empty bar
        const float fraction = readable && value > 0.0 ? static_cast<float>(eastl::min(value, 1.0)) : 0.0f;
        const char* overlay = nullptr;
        StringView text;
        if (!readable) {
            overlay = kUnreadable;
        } else if (prepared.label.state == PreparedBindingState::Ok && _reader.ReadText(*_sources, prepared.label.binding, _scratch, text) == PanelReadStatus::Ok) {
            // `ProgressBar` wants a C string, which a bound text is not promised to be
            _label.assign(text.data(), text.size());
            overlay = _label.c_str();
        }
        const float width = progress.width > 0.0f ? progress.width * ImGui::GetFontSize() : kFillWidth;
        ImGui::ProgressBar(fraction, ImVec2(width, 0.0f), overlay);
        ElementTooltip(prepared);
    }

    void PanelInterpreter::DrawTabs(const PreparedElement& prepared) {
        _label.assign(kIdSuffix);
        _label.append(prepared.element->id);
        if (!ImGui::BeginTabBar(_label.c_str())) {
            return;
        }
        for (const PreparedElement& tab : prepared.children) {
            if (tab.kind == PreparedKind::Tab && IsVisible(tab)) {
                const ScopedId id(tab.element->id.c_str());
                DrawTab(tab);
            }
        }
        ImGui::EndTabBar();
    }

    void PanelInterpreter::DrawTab(const PreparedElement& prepared) {
        const PanelTab& tab = *prepared.element->Cast<PanelTab>();
        BuildStableLabel(prepared.glyph, tab.title, tab.id);
        // Read before BeginTabItem and cleared after it, so the frame that sees the request is the frame that selects
        bool requested = false;
        if (prepared.request.state == PreparedBindingState::Ok && _reader.ReadBool(*_sources, prepared.request.binding, requested) != PanelReadStatus::Ok) {
            requested = false;
        }
        const bool selected = ImGui::BeginTabItem(_label.c_str(), nullptr, requested ? ImGuiTabItemFlags_SetSelected : ImGuiTabItemFlags_None);
        if (requested) {
            static_cast<void>(_writer.WriteBool(*_sources, prepared.request.binding, false));
        }
        bool held = false;
        if (prepared.bind.state == PreparedBindingState::Ok && _reader.ReadBool(*_sources, prepared.bind.binding, held) == PanelReadStatus::Ok && held != selected) {
            static_cast<void>(_writer.WriteBool(*_sources, prepared.bind.binding, selected));
        }
        if (selected) {
            DrawElements(prepared.children);
            ImGui::EndTabItem();
        }
    }

    void PanelInterpreter::DrawMenu(const PreparedElement& prepared) {
        if (!InMenuHost()) {
            DrawUnreadable();
            return;
        }
        const PanelMenu& menu = *prepared.element->Cast<PanelMenu>();
        // A category the host offers nothing of (the browser's Build) would be an empty popup
        if (!menu.category.empty() && prepared.children.empty() && prepared.categoryRows.empty()) {
            return;
        }
        BuildStableLabel(nullptr, menu.title, menu.id);
        if (!ImGui::BeginMenu(_label.c_str(), ReadCondition(prepared.enableWhen))) {
            return;
        }
        if (prepared.menuOpened.Opened(ImGui::GetFrameCount()) && !menu.openCommand.empty()) {
            NoteClick(menu.openCommand, StringView{});
        }
        DrawElements(prepared.children);
        DrawCategoryRows(prepared);
        ImGui::EndMenu();
    }

    void PanelInterpreter::DrawCategoryRows(const PreparedElement& prepared) {
        if (prepared.categoryRows.empty()) {
            return;
        }
        const PanelMenu& menu = *prepared.element->Cast<PanelMenu>();
        const Span<const EditorCommand> commands = GetEditorCommands();
        for (const uint32_t index : prepared.categoryRows) {
            const EditorCommand& command = commands[index];
            const ScopedId rowId(static_cast<int>(index));
            BuildStableLabel(nullptr, command.title, menu.id);
            const bool open = _chords != nullptr && _chords->IsPanelOpen(command.id.ToStringView());
            if (ImGui::MenuItem(_label.c_str(), ChordOf(command.id.ToStringView()), open)) {
                NoteClick(command.id.ToStringView(), StringView{});
            }
        }
    }

    void PanelInterpreter::DrawMenuItem(const PreparedElement& prepared) {
        if (!InMenuHost()) {
            DrawUnreadable();
            return;
        }
        const PanelMenuItem& item = *prepared.element->Cast<PanelMenuItem>();
        BuildStableLabel(prepared.glyph, item.text, item.id);
        const bool clicked = ImGui::MenuItem(_label.c_str(), ChordOf(item.command), false, ReadCondition(prepared.enableWhen));
        ElementTooltip(prepared);
        if (clicked && !item.command.empty()) {
            NoteClick(item.command, item.argument);
        }
    }

    void PanelInterpreter::DrawMenuItems(const PreparedElement& prepared) {
        if (!InMenuHost()) {
            DrawUnreadable();
            return;
        }
        const PanelMenuItems& items = *prepared.element->Cast<PanelMenuItems>();
        size_t count = 0;
        if (prepared.bind.state != PreparedBindingState::Ok || _reader.ListCount(*_sources, prepared.bind.binding, count) != PanelReadStatus::Ok) {
            DrawUnreadable();
            return;
        }
        const char* chord = ChordOf(items.command);
        for (size_t row = 0; row < count; ++row) {
            const ScopedId rowId(static_cast<int>(row));
            StringView text;
            const bool readable = _reader.ReadRowText(*_sources, prepared.bind.binding, row, items.itemField, _cellScratch, text) == PanelReadStatus::Ok;
            if (!readable) {
                text = kUnreadable;
            }
            BuildStableLabel(prepared.glyph, text, items.id);
            // A row whose text cannot be read would run the command on nothing
            if (ImGui::MenuItem(_label.c_str(), chord, false, readable) && !items.command.empty()) {
                NoteClick(items.command, text);
            }
        }
    }

    void PanelInterpreter::BuildStableLabel(const char* glyph, StringView text, StringView id) {
        _label.clear();
        if (glyph != nullptr) {
            _label.append(glyph);
            if (!text.empty()) {
                _label.append(kGlyphGap);
            }
        }
        _label.append(text.data(), text.size());
        _label.append(kStableIdSuffix);
        _label.append(id.data(), id.size());
    }

    const char* PanelInterpreter::ChordOf(StringView command) {
        _chordScratch.clear();
        if (_chords != nullptr && !command.empty()) {
            const StringView chord = _chords->ChordOf(command);
            _chordScratch.append(chord.data(), chord.size());
        }
        return _chordScratch.empty() ? nullptr : _chordScratch.c_str();
    }

    void PanelInterpreter::DrawTextLine(const PreparedElement& prepared) {
        const PanelText& text = *prepared.element->Cast<PanelText>();
        StringView shown = text.text;
        if (text.text.empty() && (prepared.bind.state != PreparedBindingState::Ok || _reader.ReadText(*_sources, prepared.bind.binding, _scratch, shown) != PanelReadStatus::Ok)) {
            shown = kUnreadable;
        }
        if (prepared.glyph != nullptr) {
            // One text, so a wrapped or scrolled line keeps the glyph with its words
            _label.assign(prepared.glyph);
            _label.append(kGlyphGap);
            _label.append(shown.data(), shown.size());
            shown = _label;
        }
        const ScopedTextStyle style(text.style);
        const auto draw = [&] {
            if (text.maxLines == 0) {
                DrawLines(text.wrap, shown);
                return;
            }
            // The region is as high as its lines in the font drawn in, so it is sized inside the mono scope
            const float height = static_cast<float>(text.maxLines) * ImGui::GetTextLineHeightWithSpacing();
            if (ImGui::BeginChild("##lines", ImVec2(0.0f, height), ImGuiChildFlags_Borders | ImGuiChildFlags_AlwaysUseWindowPadding, ImGuiWindowFlags_HorizontalScrollbar)) {
                DrawLines(text.wrap, shown);
            }
            ImGui::EndChild();
        };
        if (text.mono) {
            const ScopedMonoFont mono;
            draw();
        } else {
            draw();
        }
        ElementTooltip(prepared);
    }

    void PanelInterpreter::DrawLines(bool wrap, StringView shown) const {
        if (wrap) {
            // A popup takes its width from what it holds: a text that wraps at that width is a column of letters in the popup's first frame, which is then
            // placed for that height, over its button
            float wrapAt = 0.0f;
            if (_inDropdown) {
                const float room = ImGui::GetMainViewport()->WorkSize.x - 2.0f * ImGui::GetStyle().WindowPadding.x;
                wrapAt = ImGui::GetCursorPosX() + eastl::min(kDropdownWrapInEm * ImGui::GetFontSize(), room);
            }
            ImGui::PushTextWrapPos(wrapAt);
        }
        TextOf(shown);
        if (wrap) {
            ImGui::PopTextWrapPos();
        }
    }

    void PanelInterpreter::DrawButton(const PreparedElement& prepared) {
        const PanelButton& button = *prepared.element->Cast<PanelButton>();
        const bool enabled = ReadCondition(prepared.enableWhen);
        ImGui::BeginDisabled(!enabled);
        ImGui::PushItemFlag(ImGuiItemFlags_NoNav, !button.navigable);
        ImGui::PushItemFlag(ImGuiItemFlags_ButtonRepeat, button.repeat);
        const ScopedButtonFill fill(button.fill, ReadCondition(prepared.fillWhen));
        const float widthPixels = button.width == kPanelFillLineWidth ? kFillWidth : button.width * ImGui::GetFontSize();
        bool clicked = false;
        if (prepared.label.state != PreparedBindingState::Empty) {
            clicked = DrawBoundLabelButton(prepared, button.text, widthPixels);
        } else if (prepared.glyph != nullptr && button.text.empty()) {
            clicked = IconButton(prepared.glyph, nullptr, button.id.c_str());
        } else if (prepared.glyph != nullptr) {
            clicked = IconTextButton(prepared.glyph, button.text.c_str(), nullptr, widthPixels);
        } else {
            clicked = BlendedButton(button.text.empty() ? "##button" : button.text.c_str(), widthPixels);
        }
        ElementTooltip(prepared, enabled ? StringView{} : StringView(button.disabledTooltip));
        ImGui::PopItemFlag();
        ImGui::PopItemFlag();
        ImGui::EndDisabled();
        if (clicked && button.closePopup && _inDropdown) {
            ImGui::CloseCurrentPopup();
        }
        if (clicked && !button.command.empty()) {
            NoteClick(button.command, button.argument);
        }
    }

    bool PanelInterpreter::DrawBoundLabelButton(const PreparedElement& prepared, StringView literal, float widthPixels) {
        StringView text = literal;
        StringView bound;
        if (prepared.label.state == PreparedBindingState::Ok && _reader.ReadText(*_sources, prepared.label.binding, _scratch, bound) == PanelReadStatus::Ok) {
            text = bound;
        }
        BuildStableLabel(prepared.glyph, text, prepared.element->id);
        if (prepared.glyph == nullptr || !text.empty()) {
            return BlendedButton(_label.c_str(), widthPixels);
        }
        // The square of `IconButton`, under the id the button has with a text
        const float side = ImGui::GetFrameHeight();
        ImGui::PushStyleVarX(ImGuiStyleVar_FramePadding, 0.0f);
        const bool clicked = BlendedButton(_label.c_str(), side, side);
        ImGui::PopStyleVar();
        return clicked;
    }

    void PanelInterpreter::FillInputBuffer(StringView current) {
        const size_t size = FittingBytes(current, kInputBufferSize - 1);
        std::memcpy(_inputBuffer, current.data(), size);
        _inputBuffer[size] = '\0';
    }

    bool PanelInterpreter::DrawTextBox(const char* label, StringView current, const char* hint, float widthPixels, bool enterOnly) {
        ImGuiInputTextFlags flags = enterOnly ? ImGuiInputTextFlags_EnterReturnsTrue : ImGuiInputTextFlags_None;
        if (!FitsInputBuffer(current)) {
            flags |= ImGuiInputTextFlags_ReadOnly;
        }
        FillInputBuffer(current);
        if (widthPixels != 0.0f) {
            ImGui::SetNextItemWidth(widthPixels);
        }
        if (hint != nullptr) {
            return ImGui::InputTextWithHint(label, hint, _inputBuffer, sizeof(_inputBuffer), flags);
        }
        return ImGui::InputText(label, _inputBuffer, sizeof(_inputBuffer), flags);
    }

    void PanelInterpreter::DrawInput(const PreparedElement& prepared) {
        const PanelInput& input = *prepared.element->Cast<PanelInput>();
        StringView shown;
        if (prepared.bind.state != PreparedBindingState::Ok || _reader.ReadText(*_sources, prepared.bind.binding, _scratch, shown) != PanelReadStatus::Ok) {
            DrawUnreadable();
            return;
        }
        _label.assign(kIdSuffix);
        _label.append(input.id);
        if (input.focus && ImGui::IsWindowAppearing()) {
            ImGui::SetKeyboardFocusHere();
        }
        if (eastl::find(_outsideWrites.begin(), _outsideWrites.end(), input.bind) != _outsideWrites.end()) {
            if (ImGuiInputTextState* const state = ImGui::GetInputTextState(ImGui::GetID(_label.c_str()))) {
                state->ReloadUserBufAndKeepSelection();
            }
        }
        // `EnterReturnsTrue` turns the result into "Enter was pressed", so a change is asked of the item; the loader keeps a submit off a multiline field
        const bool submits = !input.submitCommand.empty() && input.lines == 0;
        // A label after the field needs room on the line, so a field with one takes ImGui's default width (0) as one with `fill` false does
        const bool fills = input.fill && input.text.empty();
        const float width = input.width > 0.0f ? input.width * ImGui::GetFontSize() : (fills ? kFillWidth : 0.0f);
        ImGui::BeginDisabled(!ReadCondition(prepared.enableWhen));
        const bool fits = FitsInputBuffer(shown);
        bool result = false;
        if (input.lines > 0) {
            FillInputBuffer(shown);
            const ImGuiInputTextFlags flags = ImGuiInputTextFlags_Multiline | (fits ? ImGuiInputTextFlags_None : ImGuiInputTextFlags_ReadOnly);
            const ImGuiStyle& style = ImGui::GetStyle();
            const ImVec2 size(width, static_cast<float>(input.lines) * ImGui::GetTextLineHeight() + style.FramePadding.y * 2.0f);
            // `InputTextMultiline` takes no hint; this is the call it makes, with the hint
            result = ImGui::InputTextEx(_label.c_str(), OrNull(prepared.hint), _inputBuffer, static_cast<int>(sizeof(_inputBuffer)), size, flags);
        } else {
            result = DrawTextBox(_label.c_str(), shown, OrNull(prepared.hint), width, submits);
        }
        if (submits ? ImGui::IsItemEdited() : result) {
            // A field that is not a `String` reads fine but refuses the write: the text then comes back as it was next frame
            static_cast<void>(_writer.WriteText(*_sources, prepared.bind.binding, StringView(_inputBuffer)));
        }
        if (!input.commitCommand.empty() && ImGui::IsItemDeactivatedAfterEdit()) {
            NoteClick(input.commitCommand, StringView{});
        }
        if (submits && result) {
            NoteClick(input.submitCommand, StringView{});
        }
        ElementTooltip(prepared, fits ? StringView() : kTooLongToEdit);
        DrawTrailingText(input.text);
        ImGui::EndDisabled();
    }

    void PanelInterpreter::DrawField(const PreparedElement& prepared, bool openCompound) {
        TypedRef object;
        if (prepared.bind.state == PreparedBindingState::Ok) {
            object = _sources->Find(prepared.bind.binding.source);
        }
        if (!object || object.type->acceptVisitor == nullptr) {
            DrawUnreadable();
            return;
        }
        // The visitor numbers its widgets from a counter, so it starts again for each element: the ids stay the same from frame to frame
        _inspector = ImGuiPropertyVisitor();
        if (prepared.bind.binding.path.empty()) {
            ImGui::BeginDisabled(object.isConst);
            object.type->acceptVisitor(object.Address(), _inspector);
            ImGui::EndDisabled();
            return;
        }
        _single.Reset();
        _single.SetFieldName(prepared.bind.binding.path);
        if (openCompound) {
            // Consumed by the next item: the tree node of the field when it is an object or a list, otherwise the field's own widget
            ImGui::SetNextItemOpen(true, ImGuiCond_Once);
        }
        ImGui::BeginDisabled(object.isConst);
        object.type->acceptVisitor(object.Address(), _single);
        ImGui::EndDisabled();
        if (!_single.FoundField()) {
            DrawUnreadable();
        }
    }

    bool PanelInterpreter::ReadArgument(const PanelBinding& list, size_t row, StringView path, StringView& out) {
        out = StringView{};
        return path.empty() || _reader.ReadRowText(*_sources, list, row, path, _scratch, out) == PanelReadStatus::Ok;
    }

    bool PanelInterpreter::ReadRowCondition(const PanelBinding& list, size_t row, StringView path) {
        bool value = true;
        if (!path.empty() && _reader.ReadRowBool(*_sources, list, row, path, value) != PanelReadStatus::Ok) {
            return true;
        }
        return value;
    }

    bool PanelInterpreter::ReadRowFlag(const PanelBinding& list, size_t row, StringView path) {
        bool value = false;
        return !path.empty() && _reader.ReadRowBool(*_sources, list, row, path, value) == PanelReadStatus::Ok && value;
    }

    void PanelInterpreter::DrawTable(const PreparedElement& prepared) {
        const PanelTable& table = *prepared.element->Cast<PanelTable>();
        size_t count = 0;
        if (prepared.bind.state != PreparedBindingState::Ok || prepared.columns.empty() || _reader.ListCount(*_sources, prepared.bind.binding, count) != PanelReadStatus::Ok) {
            DrawUnreadable();
            return;
        }
        const size_t rows = table.maxRows > 0 ? eastl::min(count, static_cast<size_t>(table.maxRows)) : count;
        ImGuiTableFlags flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp;
        if (table.borders) {
            flags |= ImGuiTableFlags_Borders;
        }
        // A list that fits in `scrollRows` is an ordinary table: no scrollbar, no room left empty
        const bool scrolls = table.scrollRows > 0 && rows > static_cast<size_t>(table.scrollRows);
        ImVec2 outerSize(0.0f, 0.0f);
        if (scrolls) {
            flags |= ImGuiTableFlags_ScrollY;
            // A row is as high as its tallest cell: a button, an input or a checkbox is a frame, a text a line
            bool hasFrame = false;
            for (const PreparedColumn& column : prepared.columns) {
                const PanelColumnType type = column.column->type;
                hasFrame = hasFrame || type == PanelColumnType::Button || type == PanelColumnType::Input || type == PanelColumnType::Checkbox;
            }
            const float rowHeight = (hasFrame ? ImGui::GetFrameHeight() : ImGui::GetTextLineHeight()) + ImGui::GetStyle().CellPadding.y * 2.0f;
            const float headerRows = table.header ? 1.0f : 0.0f;
            outerSize.y = (static_cast<float>(table.scrollRows) + headerRows) * rowHeight;
        }
        if (!ImGui::BeginTable("table", static_cast<int>(prepared.columns.size()), flags, outerSize)) {
            return;
        }
        MeasureNewTable(*ImGui::GetCurrentTable());
        if (table.header) {
            for (const PreparedColumn& column : prepared.columns) {
                ImGui::TableSetupColumn(column.column->title.c_str());
            }
            if (scrolls) {
                ImGui::TableSetupScrollFreeze(0, 1);
            }
            ImGui::TableHeadersRow();
        }
        DrawRows(prepared, rows, scrolls);
        ImGui::EndTable();
    }

    void PanelInterpreter::DrawRows(const PreparedElement& prepared, size_t rows, bool clipped) {
        const auto drawRow = [&](size_t row) {
            ImGui::TableNextRow();
            const ScopedId rowId(static_cast<int>(row));
            for (size_t column = 0; column < prepared.columns.size(); ++column) {
                ImGui::TableSetColumnIndex(static_cast<int>(column));
                const ScopedId columnId(prepared.columns[column].column->id.c_str());
                DrawCell(prepared.columns[column], prepared.bind.binding, row);
            }
        };
        if (!clipped) {
            for (size_t row = 0; row < rows; ++row) {
                drawRow(row);
            }
            return;
        }
        // A row outside the window is not submitted, so the control API does not see it either
        ImGuiListClipper clipper;
        clipper.Begin(static_cast<int>(rows));
        while (clipper.Step()) {
            for (int row = clipper.DisplayStart; row < clipper.DisplayEnd; ++row) {
                drawRow(static_cast<size_t>(row));
            }
        }
    }

    void PanelInterpreter::DrawCell(const PreparedColumn& prepared, const PanelBinding& list, size_t row) {
        const PanelColumn& column = *prepared.column;
        if (column.type == PanelColumnType::Button) {
            DrawButtonCell(prepared, list, row);
            return;
        }
        if (column.type == PanelColumnType::Input) {
            DrawInputCell(prepared, list, row);
            return;
        }
        if (column.type == PanelColumnType::Checkbox) {
            DrawCheckboxCell(prepared, list, row);
            return;
        }

        PanelTextStyle style = PanelTextStyle::Normal;
        if (!column.styleField.empty()) {
            StringView name;
            if (_reader.ReadRowText(*_sources, list, row, column.styleField, _styleScratch, name) == PanelReadStatus::Ok) {
                style = EnumUtils<PanelTextStyle>::Cast(name).value_or(PanelTextStyle::Normal);
            }
        }
        StringView text;
        if (_reader.ReadRowText(*_sources, list, row, column.field, _scratch, text) != PanelReadStatus::Ok) {
            DrawUnreadable();
            return;
        }
        const ScopedTextStyle scoped(style);
        if (column.type != PanelColumnType::Selectable) {
            TextOf(text);
            RowTooltip(column.tooltip, list, row, column.tooltipField);
            return;
        }
        // The label is the text of the cell and a suffix, so an empty cell is still an item
        _label.assign(text.data(), text.size());
        _label.append(kSelectableSuffix);
        const bool selected = ReadRowFlag(list, row, column.selectedField);
        bool clicked = false;
        {
            const ScopedSelectedRowHover hover(selected);
            clicked = ImGui::Selectable(_label.c_str(), selected, ImGuiSelectableFlags_None, TouchRowSize());
        }
        if (selected && ImGui::TableGetColumnIndex() == 0) {
            DrawRowMark(RowMark::Selection, ImGui::GetItemRectMin().y, ImGui::GetItemRectMax().y);
        }
        RowTooltip(column.tooltip, list, row, column.tooltipField);
        if (clicked && column.closePopup && _inDropdown) {
            ImGui::CloseCurrentPopup();
        }
        if (clicked && !column.command.empty()) {
            StringView argument;
            if (ReadArgument(list, row, column.argument, argument)) {
                NoteClick(column.command, argument);
            }
        }
    }

    void PanelInterpreter::DrawButtonCell(const PreparedColumn& prepared, const PanelBinding& list, size_t row) {
        const PanelColumn& column = *prepared.column;
        StringView argument;
        const bool readable = ReadArgument(list, row, column.argument, argument);
        // A button whose argument cannot be read would run its command on nothing
        ImGui::BeginDisabled(!readable || !ReadRowCondition(list, row, column.enableField));
        bool clicked = false;
        if (column.field.empty()) {
            const char* glyph = prepared.glyph != nullptr ? prepared.glyph : (column.title.empty() ? kUnreadable : column.title.c_str());
            clicked = IconButton(glyph, nullptr, column.id.c_str());
        } else {
            // Its own scratch: `argument` may still view `_scratch`
            StringView text;
            if (_reader.ReadRowText(*_sources, list, row, column.field, _cellScratch, text) != PanelReadStatus::Ok) {
                text = kUnreadable;
            }
            // `##<column id>` only keeps the column id out of sight; the row's ScopedId is what separates equal texts
            _label.clear();
            if (prepared.glyph != nullptr) {
                _label.append(prepared.glyph);
                _label.append(kGlyphGap);
            }
            _label.append(text.data(), text.size());
            _label.append(kIdSuffix);
            _label.append(column.id);
            clicked = BlendedButton(_label.c_str());
        }
        RowTooltip(column.tooltip, list, row, column.tooltipField);
        ImGui::EndDisabled();
        if (clicked && readable && column.closePopup && _inDropdown) {
            ImGui::CloseCurrentPopup();
        }
        if (clicked && readable && !column.command.empty()) {
            NoteClick(column.command, argument);
        }
    }

    void PanelInterpreter::DrawInputCell(const PreparedColumn& prepared, const PanelBinding& list, size_t row) {
        const PanelColumn& column = *prepared.column;
        StringView text;
        if (_reader.ReadRowText(*_sources, list, row, column.field, _scratch, text) != PanelReadStatus::Ok) {
            DrawUnreadable();
            return;
        }
        _label.assign(kIdSuffix);
        _label.append(column.id);
        ImGui::BeginDisabled(!ReadRowCondition(list, row, column.enableField));
        const bool fits = FitsInputBuffer(text);
        if (DrawTextBox(_label.c_str(), text, OrNull(prepared.hint), kFillWidth)) {
            static_cast<void>(_writer.WriteRowText(*_sources, list, row, column.field, StringView(_inputBuffer)));
        }
        ImGui::EndDisabled();
        if (fits) {
            RowTooltip(column.tooltip, list, row, column.tooltipField);
        } else if (TooltipHovered()) {
            ShowTooltip(kTooLongToEdit);
        }
    }

    void PanelInterpreter::DrawCheckboxCell(const PreparedColumn& prepared, const PanelBinding& list, size_t row) {
        const PanelColumn& column = *prepared.column;
        bool value = false;
        if (_reader.ReadRowBool(*_sources, list, row, column.field, value) != PanelReadStatus::Ok) {
            DrawUnreadable();
            return;
        }
        // A copy: a row's text is no C string. `##<column id>` only keeps the column id out of sight; the row's ScopedId separates equal texts
        _label.clear();
        if (!column.labelField.empty()) {
            StringView text;
            if (_reader.ReadRowText(*_sources, list, row, column.labelField, _cellScratch, text) != PanelReadStatus::Ok) {
                text = kUnreadable;
            }
            _label.append(text.data(), text.size());
        }
        _label.append(kIdSuffix);
        _label.append(column.id);
        ImGui::BeginDisabled(!ReadRowCondition(list, row, column.enableField));
        if (ImGui::Checkbox(_label.c_str(), &value)) {
            static_cast<void>(_writer.WriteRowBool(*_sources, list, row, column.field, value));
        }
        ImGui::EndDisabled();
        RowTooltip(column.tooltip, list, row, column.tooltipField);
    }

    void PanelInterpreter::DrawSlot(const PreparedElement& prepared) {
        PanelSlotDraw* draw = _slots != nullptr ? _slots->Find(prepared.element->Cast<PanelSlot>()->name) : nullptr;
        if (draw != nullptr) {
            (*draw)();
        } else {
            DrawUnreadable();
        }
    }

}  // namespace BECore
