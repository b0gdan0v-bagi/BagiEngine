#include "PanelControlSurface.h"

#include <BECore/Utils/AsciiText.h>
#include <BECore/Widgets/PanelAssets/PanelAssetLimits.h>
#include <BECore/Widgets/PanelAssets/PanelElements.h>
#include <cmath>

namespace BECore {

    namespace {

        PanelChainTerm MakeTerm(StringView text, bool whenUnreadable) {
            PanelChainTerm term;
            term.text = String(text);
            term.whenUnreadable = whenUnreadable;
            auto parsed = ParsePanelCondition(text);
            if (parsed.has_value()) {
                term.parsed = true;
                term.condition = std::move(*parsed);
            }
            return term;
        }

        /// What the asset names, walked as the validator walks it: a null child is skipped, the depth and the element count are the limits'
        class Collector {
        public:
            Vector<PanelControlInfo> Run(const PanelAsset& asset) {
                Walk(asset.elements, 1);
                for (PanelControlInfo& state : _states) {
                    _controls.push_back(std::move(state));
                }
                return std::move(_controls);
            }

        private:
            /// The bindings a condition reads, each once, as read-only states
            void AddStates(StringView text) {
                auto condition = ParsePanelCondition(text);
                if (!condition.has_value()) {
                    return;
                }
                for (const Vector<PanelConditionTerm>& alternative : condition->alternatives) {
                    for (const PanelConditionTerm& term : alternative) {
                        String bindText = Format("{}.{}", term.binding.source, term.binding.path);
                        auto parsed = ParseBinding(bindText);
                        if (!parsed.has_value() || !_stateKeys.insert(bindText).second) {
                            continue;
                        }
                        PanelControlInfo& info = _states.emplace_back();
                        info.kind = PanelControlKind::State;
                        info.id = bindText;
                        info.label = bindText;
                        info.bindText = std::move(bindText);
                        info.bind = std::move(*parsed);
                    }
                }
            }

            void PushVisible(StringView text, bool whenUnreadable) {
                if (!text.empty()) {
                    AddStates(text);
                    _visible.push_back(MakeTerm(text, whenUnreadable));
                }
            }

            void PushEnable(StringView text) {
                if (!text.empty()) {
                    AddStates(text);
                    _enable.push_back(MakeTerm(text, true));
                }
            }

            void Walk(const Vector<IntrusivePtr<PanelElement>>& list, size_t depth) {
                if (depth > PanelAssetLimits::kMaxDepth) {
                    return;
                }
                for (const IntrusivePtr<PanelElement>& child : list) {
                    const PanelElement* element = child.Get();
                    if (element == nullptr) {
                        continue;
                    }
                    if (++_elementCount > PanelAssetLimits::kMaxElements) {
                        return;
                    }
                    const size_t visibleMark = _visible.size();
                    const size_t enableMark = _enable.size();
                    PushVisible(element->visible, true);
                    if (const PanelPopup* popup = element->Cast<PanelPopup>()) {
                        PushVisible(popup->open, false);
                    }
                    Visit(*element);
                    if (const PanelButton* button = element->Cast<PanelButton>()) {
                        AddStates(button->enableWhen);
                    }
                    if (const PanelDropdown* dropdown = element->Cast<PanelDropdown>()) {
                        PushEnable(dropdown->enableWhen);
                    } else if (const PanelMenu* menu = element->Cast<PanelMenu>()) {
                        PushEnable(menu->enableWhen);
                    }
                    Walk(element->elements, depth + 1);
                    _visible.resize(visibleMark);
                    _enable.resize(enableMark);
                }
            }

            /// A new info for @p element, or null when its binding does not parse
            PanelControlInfo* Make(const PanelElement& element, PanelControlKind kind, StringView bindText, StringView label, bool withChains = true) {
                auto parsed = ParseBinding(bindText);
                if (!parsed.has_value()) {
                    return nullptr;
                }
                PanelControlInfo& info = _controls.emplace_back();
                info.id = element.id;
                info.kind = kind;
                info.bindText = String(bindText);
                info.bind = std::move(*parsed);
                info.label = label.empty() ? element.id : String(label);
                info.tooltip = element.tooltip;
                if (withChains) {
                    info.visibleChain = _visible;
                    info.enableChain = _enable;
                }
                return &info;
            }

            void Visit(const PanelElement& element) {
                if (const PanelInput* input = element.Cast<PanelInput>()) {
                    const size_t enableMark = _enable.size();
                    PushEnable(input->enableWhen);
                    const StringView label = !input->text.empty() ? StringView(input->text) : StringView(input->hint);
                    if (PanelControlInfo* info = Make(element, PanelControlKind::Text, input->bind, label)) {
                        info->submitCommand = input->submitCommand;
                        info->commitCommand = input->commitCommand;
                        info->lines = input->lines;
                    }
                    _enable.resize(enableMark);
                } else if (const PanelCheckbox* checkbox = element.Cast<PanelCheckbox>()) {
                    const size_t enableMark = _enable.size();
                    PushEnable(checkbox->enableWhen);
                    Make(element, PanelControlKind::Bool, checkbox->bind, checkbox->text);
                    _enable.resize(enableMark);
                } else if (const PanelNumber* number = element.Cast<PanelNumber>()) {
                    const size_t enableMark = _enable.size();
                    PushEnable(number->enableWhen);
                    if (PanelControlInfo* info = Make(element, PanelControlKind::Number, number->bind, number->text)) {
                        info->min = static_cast<double>(number->min);
                        info->max = static_cast<double>(number->max);
                        info->commitCommand = number->commitCommand;
                    }
                    _enable.resize(enableMark);
                } else if (const PanelCombo* combo = element.Cast<PanelCombo>()) {
                    VisitCombo(element, *combo);
                } else if (const PanelRadio* radio = element.Cast<PanelRadio>()) {
                    VisitRadio(element, *radio);
                } else if (const PanelText* text = element.Cast<PanelText>()) {
                    if (!text->bind.empty()) {
                        Make(element, PanelControlKind::Readout, text->bind, StringView{});
                    }
                } else if (const PanelField* field = element.Cast<PanelField>()) {
                    Make(element, PanelControlKind::Readout, field->bind, field->label);
                } else if (const PanelProgress* progress = element.Cast<PanelProgress>()) {
                    Make(element, PanelControlKind::Readout, progress->bind, StringView{});
                } else if (const PanelTable* table = element.Cast<PanelTable>()) {
                    VisitTable(element, *table);
                }
            }

            void VisitCombo(const PanelElement& element, const PanelCombo& combo) {
                const size_t enableMark = _enable.size();
                PushEnable(combo.enableWhen);
                PanelControlInfo* info = Make(element, PanelControlKind::Choice, combo.bind, combo.text);
                if (info != nullptr && !combo.items.empty()) {
                    auto items = ParseBinding(combo.items);
                    if (items.has_value()) {
                        info->hasItems = true;
                        info->items = std::move(*items);
                        info->itemField = combo.itemField;
                        info->separatorField = combo.separatorField;
                        info->enableField = combo.enableField;
                    } else {
                        // A combo whose list cannot be read is no control: left as an enum combo it would take names of the wrong field
                        _controls.pop_back();
                    }
                }
                _enable.resize(enableMark);
            }

            void VisitRadio(const PanelElement& element, const PanelRadio& radio) {
                auto bind = ParseBinding(radio.bind);
                if (!bind.has_value()) {
                    return;
                }
                PanelChoiceValue value;
                value.literal = radio.value;
                value.term.binding = *bind;
                value.term.compare = PanelCompare::Equal;
                if (!ParsePanelConditionLiteral(radio.value, value.term).has_value()) {
                    return;
                }
                value.match.alternatives.emplace_back().push_back(value.term);
                value.visibleChain = _visible;
                value.enableChain = _enable;
                if (!radio.enableWhen.empty()) {
                    value.enableChain.push_back(MakeTerm(radio.enableWhen, true));
                }

                const auto found = _radioGroups.find(radio.bind);
                if (found != _radioGroups.end()) {
                    _controls[found->second].values.push_back(std::move(value));
                    return;
                }
                PanelControlInfo* info = Make(element, PanelControlKind::Choice, radio.bind, radio.bind, false);
                if (info != nullptr) {
                    info->values.push_back(std::move(value));
                    _radioGroups[radio.bind] = _controls.size() - 1;
                }
            }

            void VisitTable(const PanelElement& element, const PanelTable& table) {
                PanelControlInfo* info = Make(element, PanelControlKind::Table, table.source, StringView{});
                if (info == nullptr) {
                    return;
                }
                for (const PanelColumn& column : table.columns) {
                    // A button with no field is an icon with no value
                    if (column.type == PanelColumnType::Button && column.field.empty()) {
                        continue;
                    }
                    info->columns.push_back({column.id, column.field});
                }
            }

            Vector<PanelControlInfo> _controls;
            Vector<PanelControlInfo> _states;
            HashSet<String> _stateKeys;
            Vector<PanelChainTerm> _visible;
            Vector<PanelChainTerm> _enable;
            HashMap<String, size_t> _radioGroups;
            size_t _elementCount = 0;
        };

        /// A condition that has to hold for an element to take a press
        struct PressTerm {
            StringView text;
            bool whenUnreadable = true;
        };

        StringView PressConditionOf(const PanelElement& element) {
            if (const PanelButton* button = element.Cast<PanelButton>()) {
                return button->enableWhen;
            }
            if (const PanelMenuItem* item = element.Cast<PanelMenuItem>()) {
                return item->enableWhen;
            }
            if (const PanelDropdown* dropdown = element.Cast<PanelDropdown>()) {
                return dropdown->enableWhen;
            }
            if (const PanelMenu* menu = element.Cast<PanelMenu>()) {
                return menu->enableWhen;
            }
            return {};
        }

        bool RunsOnClick(const PanelElement& element, StringView commandId) {
            if (const PanelButton* button = element.Cast<PanelButton>()) {
                return StringView(button->command) == commandId;
            }
            if (const PanelMenuItem* item = element.Cast<PanelMenuItem>()) {
                return StringView(item->command) == commandId;
            }
            if (const PanelMenuItems* items = element.Cast<PanelMenuItems>()) {
                return StringView(items->command) == commandId;
            }
            if (const PanelTable* table = element.Cast<PanelTable>()) {
                return eastl::any_of(table->columns.begin(), table->columns.end(), [commandId](const PanelColumn& column) {
                    return (column.type == PanelColumnType::Button || column.type == PanelColumnType::Selectable) && StringView(column.command) == commandId;
                });
            }
            return false;
        }

        /// Walks as `Collector` does, looking for an element a click of which runs the command; its conditions are read only once one is found
        class PressFinder {
        public:
            PressFinder(StringView commandId, FunctionRef<bool(const PressTerm&)> holds) : _commandId(commandId), _holds(holds) {}

            bool Walk(const Vector<IntrusivePtr<PanelElement>>& list, size_t depth) {
                if (depth > PanelAssetLimits::kMaxDepth) {
                    return false;
                }
                for (const IntrusivePtr<PanelElement>& child : list) {
                    const PanelElement* element = child.Get();
                    if (element == nullptr) {
                        continue;
                    }
                    if (++_elementCount > PanelAssetLimits::kMaxElements) {
                        return false;
                    }
                    const size_t mark = _chain.size();
                    Push(element->visible, true);
                    Push(PressConditionOf(*element), true);
                    if (const PanelPopup* popup = element->Cast<PanelPopup>()) {
                        Push(popup->open, false);
                    }
                    const bool found = (RunsOnClick(*element, _commandId) && ChainHolds()) || Walk(element->elements, depth + 1);
                    _chain.resize(mark);
                    if (found) {
                        return true;
                    }
                }
                return false;
            }

        private:
            void Push(StringView text, bool whenUnreadable) {
                if (!text.empty()) {
                    _chain.push_back({text, whenUnreadable});
                }
            }

            bool ChainHolds() const {
                return eastl::all_of(_chain.begin(), _chain.end(), [this](const PressTerm& term) { return _holds(term); });
            }

            StringView _commandId;
            FunctionRef<bool(const PressTerm&)> _holds;
            Vector<PressTerm> _chain;
            size_t _elementCount = 0;
        };

        bool HasControlCharacter(StringView text, bool allowLayout) {
            for (const char c : text) {
                if (AsciiText::IsControl(c) && !(allowLayout && (c == '\n' || c == '\t'))) {
                    return true;
                }
            }
            return false;
        }

    }  // namespace

    Vector<PanelControlInfo> CollectPanelControls(const PanelAsset& asset) {
        return Collector().Run(asset);
    }

    bool HasPressFor(const PanelAsset& asset, StringView commandId) {
        const auto holds = [](const PressTerm&) { return true; };
        const FunctionRef<bool(const PressTerm&)> holdsRef(holds);
        return !commandId.empty() && PressFinder(commandId, holdsRef).Walk(asset.elements, 1);
    }

    bool PanelControlSurface::CanPress(const PanelAsset& asset, const PanelDataSources& sources, StringView commandId) {
        if (commandId.empty()) {
            return false;
        }
        const auto holds = [this, &sources](const PressTerm& term) {
            const auto condition = ParsePanelCondition(term.text);
            return condition.has_value() ? EvaluatePanelCondition(_reader, sources, *condition, term.whenUnreadable, _scratch) : term.whenUnreadable;
        };
        const FunctionRef<bool(const PressTerm&)> holdsRef(holds);
        return PressFinder(commandId, holdsRef).Walk(asset.elements, 1);
    }

    PanelWriteResult PanelControlSurface::Result(PanelReadStatus status) {
        switch (status) {
            case PanelReadStatus::Ok:
                return {PanelWriteStatus::Ok, PanelReadStatus::Ok};
            case PanelReadStatus::WrongType:
                return {PanelWriteStatus::WrongType, status};
            case PanelReadStatus::BadValue:
                return {PanelWriteStatus::BadValue, status};
            default:
                return {PanelWriteStatus::Unreadable, status};
        }
    }

    bool PanelControlSurface::Holds(const Vector<PanelChainTerm>& chain, const PanelDataSources& sources, StringView* blockedBy) {
        for (const PanelChainTerm& term : chain) {
            const bool holds = term.parsed ? EvaluatePanelCondition(_reader, sources, term.condition, term.whenUnreadable, _scratch) : term.whenUnreadable;
            if (!holds) {
                if (blockedBy != nullptr) {
                    *blockedBy = term.text;
                }
                return false;
            }
        }
        return true;
    }

    bool PanelControlSurface::IsShown(const PanelControlInfo& info, const PanelDataSources& sources, StringView* blockedBy) {
        if (info.values.empty()) {
            return Holds(info.visibleChain, sources, blockedBy);
        }
        StringView first;
        for (const PanelChoiceValue& value : info.values) {
            StringView blocked;
            if (Holds(value.visibleChain, sources, &blocked)) {
                return true;
            }
            first = first.empty() ? blocked : first;
        }
        if (blockedBy != nullptr) {
            *blockedBy = first;
        }
        return false;
    }

    bool PanelControlSurface::IsEnabled(const PanelControlInfo& info, const PanelDataSources& sources, StringView* blockedBy) {
        if (info.values.empty()) {
            return Holds(info.enableChain, sources, blockedBy);
        }
        StringView first;
        for (const PanelChoiceValue& value : info.values) {
            StringView blocked;
            if (Holds(value.enableChain, sources, &blocked)) {
                return true;
            }
            first = first.empty() ? blocked : first;
        }
        if (blockedBy != nullptr) {
            *blockedBy = first;
        }
        return false;
    }

    bool PanelControlSurface::RowFlag(const PanelControlInfo& info, const PanelDataSources& sources, size_t row, StringView field, bool whenUnreadable) {
        if (field.empty()) {
            return whenUnreadable;
        }
        bool value = false;
        if (_reader.ReadRowBool(sources, info.items, row, field, value) != PanelReadStatus::Ok) {
            return whenUnreadable;
        }
        return value;
    }

    PanelValue PanelControlSurface::ReadRows(const PanelControlInfo& info, const PanelDataSources& sources, size_t maxRows) {
        PanelValue value;
        size_t count = 0;
        value.status = _reader.ListCount(sources, info.bind, count);
        if (value.status != PanelReadStatus::Ok) {
            return value;
        }
        value.kind = PanelValueKind::Rows;
        value.count = count;
        const size_t rows = eastl::min(count, maxRows);
        value.rows.reserve(rows);
        for (size_t row = 0; row < rows; ++row) {
            Vector<String>& cells = value.rows.emplace_back();
            for (const PanelColumnRef& column : info.columns) {
                StringView text;
                const bool read = _reader.ReadRowText(sources, info.bind, row, column.field, _scratch, text) == PanelReadStatus::Ok;
                cells.emplace_back(read ? text : StringView("?"));
            }
        }
        return value;
    }

    PanelValue PanelControlSurface::ReadChoice(const PanelControlInfo& info, const PanelDataSources& sources) {
        PanelValue value;
        if (!info.values.empty()) {
            // A value the field holds that no radio names selects none of them, as the group draws it
            StringView text;
            value.status = _reader.ReadText(sources, info.bind, _scratch, text);
            if (value.status != PanelReadStatus::Ok) {
                return value;
            }
            value.kind = PanelValueKind::Text;
            for (const PanelChoiceValue& radio : info.values) {
                if (EvaluatePanelCondition(_reader, sources, radio.match, false, _scratch)) {
                    value.text = radio.literal;
                    break;
                }
            }
            return value;
        }
        if (!info.hasItems) {
            Span<const StringView> names;
            value.status = _reader.EnumNames(sources, info.bind, names);
            size_t index = 0;
            if (value.status == PanelReadStatus::Ok) {
                value.status = _reader.ReadEnumIndex(sources, info.bind, index);
            }
            if (value.status == PanelReadStatus::Ok && index < names.size()) {
                value.kind = PanelValueKind::Text;
                value.text = String(names[index]);
            }
            return value;
        }
        // A list combo holds an index when its field is a number and the text of a row otherwise; a choice is the row's text either way
        double number = 0.0;
        StringView text;
        if (_reader.ReadNumber(sources, info.bind, number) == PanelReadStatus::Ok) {
            size_t count = 0;
            value.status = _reader.ListCount(sources, info.items, count);
            if (value.status != PanelReadStatus::Ok) {
                return value;
            }
            if (!(number >= 0.0) || number >= static_cast<double>(count)) {
                value.status = PanelReadStatus::NoRow;
                return value;
            }
            const auto row = static_cast<size_t>(std::llround(number));
            if (row >= count || RowFlag(info, sources, row, info.separatorField, false)) {
                value.status = PanelReadStatus::NoRow;
                return value;
            }
            value.status = _reader.ReadRowText(sources, info.items, row, info.itemField, _scratch, text);
        } else {
            value.status = _reader.ReadText(sources, info.bind, _scratch, text);
        }
        if (value.status == PanelReadStatus::Ok) {
            value.kind = PanelValueKind::Text;
            value.text = String(text);
        }
        return value;
    }

    PanelValue PanelControlSurface::Read(const PanelControlInfo& info, const PanelDataSources& sources, size_t maxRows) {
        PanelValue value;
        switch (info.kind) {
            case PanelControlKind::Bool: {
                bool flag = false;
                value.status = _reader.ReadBool(sources, info.bind, flag);
                if (value.status == PanelReadStatus::Ok) {
                    value.kind = PanelValueKind::Bool;
                    value.flag = flag;
                }
                return value;
            }
            case PanelControlKind::Number: {
                double number = 0.0;
                bool integer = false;
                value.status = _reader.ReadNumber(sources, info.bind, number, &integer);
                if (value.status == PanelReadStatus::Ok) {
                    value.kind = PanelValueKind::Number;
                    value.number = number;
                    value.integer = integer;
                }
                return value;
            }
            case PanelControlKind::Choice:
                return ReadChoice(info, sources);
            case PanelControlKind::Table:
                return ReadRows(info, sources, maxRows);
            case PanelControlKind::State: {
                bool flag = false;
                StringView text;
                // A bool is a bool and what a compare term reads is its text; the rest (a list, a `hasX` name) is what a plain term makes of it
                if (_reader.ReadBool(sources, info.bind, flag) != PanelReadStatus::Ok) {
                    value.status = _reader.ReadText(sources, info.bind, _scratch, text);
                    if (value.status == PanelReadStatus::Ok) {
                        value.kind = PanelValueKind::Text;
                        value.text = String(text);
                        return value;
                    }
                    value.status = _reader.ReadTruth(sources, info.bind, flag);
                }
                if (value.status == PanelReadStatus::Ok) {
                    value.kind = PanelValueKind::Bool;
                    value.flag = flag;
                }
                return value;
            }
            case PanelControlKind::Text:
            case PanelControlKind::Readout: {
                StringView text;
                value.status = _reader.ReadText(sources, info.bind, _scratch, text);
                if (value.status == PanelReadStatus::Ok) {
                    value.kind = PanelValueKind::Text;
                    value.text = String(text);
                }
                return value;
            }
        }
        return value;
    }

    size_t PanelControlSurface::Choices(const PanelControlInfo& info, const PanelDataSources& sources, size_t cap, Vector<String>& out) {
        size_t total = 0;
        const auto add = [&](StringView text) {
            if (total < cap) {
                out.emplace_back(text);
            }
            ++total;
        };
        if (!info.values.empty()) {
            for (const PanelChoiceValue& value : info.values) {
                add(value.literal);
            }
        } else if (!info.hasItems) {
            Span<const StringView> names;
            if (_reader.EnumNames(sources, info.bind, names) == PanelReadStatus::Ok) {
                for (const StringView name : names) {
                    add(name);
                }
            }
        } else {
            size_t count = 0;
            if (_reader.ListCount(sources, info.items, count) == PanelReadStatus::Ok) {
                for (size_t row = 0; row < count; ++row) {
                    StringView text;
                    if (RowFlag(info, sources, row, info.separatorField, false) || !RowFlag(info, sources, row, info.enableField, true)) {
                        continue;
                    }
                    if (_reader.ReadRowText(sources, info.items, row, info.itemField, _scratch, text) == PanelReadStatus::Ok) {
                        add(text);
                    }
                }
            }
        }
        return total;
    }

    PanelWriteResult PanelControlSurface::WriteEnumName(const PanelControlInfo& info, const PanelDataSources& sources, StringView name) {
        Span<const StringView> names;
        if (const PanelReadStatus status = _reader.EnumNames(sources, info.bind, names); status != PanelReadStatus::Ok) {
            return Result(status);
        }
        const auto found = eastl::find(names.begin(), names.end(), name);
        if (found == names.end()) {
            return {PanelWriteStatus::BadValue, PanelReadStatus::Ok};
        }
        return Result(_writer.WriteEnumIndex(sources, info.bind, static_cast<size_t>(found - names.begin())));
    }

    PanelWriteResult PanelControlSurface::WriteRadio(const PanelControlInfo& info, const PanelDataSources& sources, StringView text) {
        const PanelChoiceValue* chosen = nullptr;
        for (const PanelChoiceValue& value : info.values) {
            if (StringView(value.literal) == text) {
                chosen = &value;
                break;
            }
        }
        if (chosen == nullptr) {
            return {PanelWriteStatus::BadValue, PanelReadStatus::Ok};
        }
        if (!Holds(chosen->visibleChain, sources, nullptr)) {
            return {PanelWriteStatus::NotShown, PanelReadStatus::Ok};
        }
        if (!Holds(chosen->enableChain, sources, nullptr)) {
            return {PanelWriteStatus::NotEnabled, PanelReadStatus::Ok};
        }
        if (chosen->term.numeric) {
            return Result(_writer.WriteNumber(sources, info.bind, chosen->term.number));
        }
        return WriteEnumName(info, sources, chosen->term.word);
    }

    PanelWriteResult PanelControlSurface::WriteListRow(const PanelControlInfo& info, const PanelDataSources& sources, StringView text) {
        size_t count = 0;
        if (const PanelReadStatus status = _reader.ListCount(sources, info.items, count); status != PanelReadStatus::Ok) {
            return Result(status);
        }
        double current = 0.0;
        const bool byIndex = _reader.ReadNumber(sources, info.bind, current) == PanelReadStatus::Ok;
        for (size_t row = 0; row < count; ++row) {
            StringView item;
            if (_reader.ReadRowText(sources, info.items, row, info.itemField, _scratch, item) != PanelReadStatus::Ok || item != text) {
                continue;
            }
            if (RowFlag(info, sources, row, info.separatorField, false) || !RowFlag(info, sources, row, info.enableField, true)) {
                continue;
            }
            if (byIndex) {
                return Result(_writer.WriteNumber(sources, info.bind, static_cast<double>(row)));
            }
            const PanelReadStatus status = _writer.WriteText(sources, info.bind, text);
            // An enum reads as its name but takes only an index
            return status == PanelReadStatus::WrongType ? WriteEnumName(info, sources, text) : Result(status);
        }
        return {PanelWriteStatus::BadValue, PanelReadStatus::Ok};
    }

    PanelWriteResult PanelControlSurface::WriteChoice(const PanelControlInfo& info, const PanelDataSources& sources, StringView text) {
        if (!info.values.empty()) {
            return WriteRadio(info, sources, text);
        }
        return info.hasItems ? WriteListRow(info, sources, text) : WriteEnumName(info, sources, text);
    }

    PanelWriteResult PanelControlSurface::Write(const PanelControlInfo& info, const PanelDataSources& sources, const PanelValue& value) {
        if (info.kind == PanelControlKind::Readout || info.kind == PanelControlKind::Table || info.kind == PanelControlKind::State) {
            return {PanelWriteStatus::NotWritable, PanelReadStatus::Ok};
        }
        if (!IsShown(info, sources)) {
            return {PanelWriteStatus::NotShown, PanelReadStatus::Ok};
        }
        if (!IsEnabled(info, sources)) {
            return {PanelWriteStatus::NotEnabled, PanelReadStatus::Ok};
        }
        switch (info.kind) {
            case PanelControlKind::Text:
                if (value.kind != PanelValueKind::Text) {
                    return {PanelWriteStatus::WrongType, PanelReadStatus::Ok};
                }
                if (value.text.size() > kPanelInputMaxBytes || HasControlCharacter(value.text, info.lines > 0)) {
                    return {PanelWriteStatus::BadValue, PanelReadStatus::Ok};
                }
                return Result(_writer.WriteText(sources, info.bind, value.text));
            case PanelControlKind::Bool:
                if (value.kind != PanelValueKind::Bool) {
                    return {PanelWriteStatus::WrongType, PanelReadStatus::Ok};
                }
                return Result(_writer.WriteBool(sources, info.bind, value.flag));
            case PanelControlKind::Number: {
                if (value.kind != PanelValueKind::Number) {
                    return {PanelWriteStatus::WrongType, PanelReadStatus::Ok};
                }
                if (!std::isfinite(value.number)) {
                    return {PanelWriteStatus::BadValue, PanelReadStatus::Ok};
                }
                // The interpreter clamps to the asset's bounds before it writes; the writer alone only knows the field's type
                const double written = info.min < info.max ? eastl::clamp(value.number, info.min, info.max) : value.number;
                return Result(_writer.WriteNumber(sources, info.bind, written));
            }
            case PanelControlKind::Choice:
                if (value.kind != PanelValueKind::Text) {
                    return {PanelWriteStatus::WrongType, PanelReadStatus::Ok};
                }
                return WriteChoice(info, sources, value.text);
            case PanelControlKind::Table:
            case PanelControlKind::Readout:
            case PanelControlKind::State:
                break;
        }
        return {PanelWriteStatus::NotWritable, PanelReadStatus::Ok};
    }

}  // namespace BECore
