#include "StringTableSlot.h"

#include <EASTL/algorithm.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/ImGuiTheme.h>
#include <Widgets/StringTable/StringTablePanelModel.h>
#include <imgui.h>
#include <imgui_internal.h>

namespace BECore {

    namespace {

        constexpr StringView kSlotName = "stringTable";

        constexpr size_t kLabelBytes = 192;
        constexpr float kKeyWeight = 1.0f;
        constexpr float kLanguageWeight = 1.5f;
        constexpr size_t kMinRows = 6;
        /// The rows the asset's tables of places show before they scroll (`scrollRows`)
        constexpr size_t kPlaceRows = 5;
        /// The lines around those tables: the separator, the name of the key, the header and the note about C++
        constexpr size_t kSelectionLines = 4;
        constexpr size_t kLeftPlacesLines = 2;
        constexpr float kMissingAlpha = 0.25f;
        constexpr float kTooltipWidthEm = 40.0f;

        void CopyText(Span<char> out, StringView text) {
            const size_t length = eastl::min(text.size(), out.size() - 1);
            eastl::copy_n(text.data(), length, out.data());
            out[length] = '\0';
        }

        /// The whole text of a cell that does not show all of it
        void CellTooltip(StringView text) {
            if (!ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) {
                return;
            }
            const float width = ImGui::CalcTextSize(text.data(), text.data() + text.size()).x + ImGui::GetStyle().FramePadding.x * 2.0f;
            if (width <= ImGui::GetItemRectSize().x && text.find('\n') == StringView::npos) {
                return;
            }
            if (!ImGui::BeginTooltip()) {
                return;
            }
            ImGui::PushTextWrapPos(kTooltipWidthEm * ImGui::GetFontSize());
            ImGui::TextUnformatted(text.data(), text.data() + text.size());
            ImGui::PopTextWrapPos();
            ImGui::EndTooltip();
        }

    }  // namespace

    void StringTableSlot::Register() {
        _slot = PanelSlots::GetInstance().Register(kSlotName, [this] { Draw(); });
    }

    void StringTableSlot::CommitPending() {
        if (_editId == 0) {
            return;
        }
        if (HasPendingChange()) {
            const CellAddress cell = *FindEdited();
            _model.SetText(cell.row, cell.language, StringView{_editBuffer.data()}, cell.form);
        }
        DropPending();
    }

    void StringTableSlot::DropPending() {
        if (_editId != 0) {
            _endedId = _editId;
            _editId = 0;
        }
    }

    bool StringTableSlot::HasPendingChange() const {
        if (_editId == 0) {
            return false;
        }
        const Optional<CellAddress> cell = FindEdited();
        return cell && _model.GetDocument().GetText(cell->row, cell->language, cell->form).value_or(StringView{}) != StringView{_editBuffer.data()};
    }

    Optional<StringTableSlot::CellAddress> StringTableSlot::FindEdited() const {
        const StringTableDocument& document = _model.GetDocument();
        const Optional<size_t> row = document.FindRow(_editKey);
        const Vector<PoolString>& languages = document.GetLanguages();
        const auto language = eastl::find(languages.begin(), languages.end(), _editLanguage);
        if (!row || language == languages.end()) {
            return std::nullopt;
        }
        return CellAddress{*row, static_cast<size_t>(language - languages.begin()), _editForm};
    }

    void StringTableSlot::Draw() {
        // A field left active after its edit ended would take typing that goes nowhere
        if (_endedId != 0 && ImGui::GetActiveID() == _endedId) {
            ImGui::ClearActiveID();
        }
        _endedId = 0;

        if (_model.GetShownRows().empty()) {
            ImGui::TextDisabled("%s", _model.GetDocument().GetRowCount() == 0 ? "The table has no key" : "No key matches");
        } else {
            DrawTable();
        }

        if (_editId != 0 && ImGui::GetActiveID() != _editId) {
            CommitPending();
        }
        if (!_clickedKey.empty()) {
            _model.RunCommand(PoolString(EditorCommandIds::kStringTableSelect).ToStringView(), _clickedKey);
            _clickedKey.clear();
        }
    }

    void StringTableSlot::DrawTable() {
        const StringTableDocument& document = _model.GetDocument();
        const Vector<PoolString>& languages = document.GetLanguages();
        const float rowHeight = ImGui::GetFrameHeight() + ImGui::GetStyle().CellPadding.y * 2.0f;
        const float height = eastl::max(ImGui::GetContentRegionAvail().y - GetFooterHeight(), rowHeight * static_cast<float>(kMinRows));
        constexpr ImGuiTableFlags flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_Borders | ImGuiTableFlags_Resizable | ImGuiTableFlags_ScrollY;
        if (!ImGui::BeginTable("##cells", static_cast<int>(languages.size()) + 1, flags, ImVec2(0.0f, height))) {
            return;
        }
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn("Key", ImGuiTableColumnFlags_WidthStretch, kKeyWeight);
        for (const PoolString language : languages) {
            ImGui::TableSetupColumn(language.CStr(), ImGuiTableColumnFlags_WidthStretch, kLanguageWeight);
        }
        ImGui::TableHeadersRow();

        const Vector<StringTableShownRow>& rows = _model.GetShownRows();
        ImGuiListClipper clipper;
        clipper.Begin(static_cast<int>(rows.size()));
        while (clipper.Step()) {
            for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i) {
                const StringTableShownRow& shown = rows[static_cast<size_t>(i)];
                const StringView key = document.GetKey(shown.row);
                ImGui::TableNextRow();
                ImGui::PushID(key.data(), key.data() + key.size());
                // 0 for a plain key, so the forms of one key have ids of their own however long it is
                ImGui::PushID(shown.form ? static_cast<int>(*shown.form) + 1 : 0);
                ImGui::TableNextColumn();
                DrawKey(shown.row, shown.form, shown.differs);
                for (size_t language = 0; language < languages.size(); ++language) {
                    ImGui::TableNextColumn();
                    DrawCell(shown.row, language, shown.form);
                }
                ImGui::PopID();
                ImGui::PopID();
            }
        }
        ImGui::EndTable();
    }

    void StringTableSlot::DrawKey(size_t row, Optional<UIPluralCategory> form, bool differs) {
        const StringView key = _model.GetDocument().GetKey(row);
        char label[kLabelBytes];
        if (form) {
            const StringView name = UIPlural::GetName(*form);
            ImFormatString(label, sizeof(label), "%.*s [%.*s]##key", static_cast<int>(key.size()), key.data(), static_cast<int>(name.size()), name.data());
        } else {
            ImFormatString(label, sizeof(label), "%.*s##key", static_cast<int>(key.size()), key.data());
        }
        ImGui::AlignTextToFramePadding();
        if (differs) {
            ImGui::PushStyleColor(ImGuiCol_Text, GetImGuiPalette().warning);
        }
        if (ImGui::Selectable(label, StringView{_model.GetView().selectedKey} == key)) {
            _clickedKey.assign(key.data(), key.size());
        }
        if (differs) {
            ImGui::PopStyleColor();
            ImGui::SetItemTooltip("The languages do not name the same {placeholders}");
        }
    }

    void StringTableSlot::DrawCell(size_t row, size_t language, Optional<UIPluralCategory> form) {
        const StringTableDocument& document = _model.GetDocument();
        const PoolString languageId = document.GetLanguages()[language];
        const StringView key = document.GetKey(row);
        const Optional<StringView> text = document.GetText(row, language, form);
        const bool taken = !form || (document.GetCellForms(row, language) & UIPlural::Bit(*form)) != 0;
        const bool missing = taken && !text;
        const StringView value = text.value_or(StringView{});

        ImGui::PushID(languageId.CStr());
        // The key, the language and the form are in the label too: the control API finds a cell by a part of it
        const StringView formName = form ? UIPlural::GetName(*form) : StringView{};
        char label[kLabelBytes];
        ImFormatString(label, sizeof(label), "##%.*s:%s%s%.*s", static_cast<int>(key.size()), key.data(), languageId.CStr(), form ? ":" : "", static_cast<int>(formName.size()), formName.data());
        const ImGuiID id = ImGui::GetID(label);
        const bool edited = id == _editId;
        const bool tooLong = value.size() >= kCellBytes;
        char shown[kCellBytes];
        if (!edited) {
            CopyText(shown, value);
        }

        if (missing) {
            ImVec4 fill = GetImGuiPalette().warning;
            fill.w = kMissingAlpha;
            ImGui::PushStyleColor(ImGuiCol_FrameBg, fill);
        }
        ImGui::SetNextItemWidth(-FLT_MIN);
        ImGui::BeginDisabled(!taken);
        ImGui::InputTextWithHint(label, missing ? "missing" : "", edited ? _editBuffer.data() : shown, kCellBytes, tooLong ? ImGuiInputTextFlags_ReadOnly : ImGuiInputTextFlags_None);
        ImGui::EndDisabled();
        if (missing) {
            ImGui::PopStyleColor();
        }
        if (!edited) {
            CellTooltip(value);
        }

        if (!edited && !tooLong && ImGui::IsItemActivated()) {
            // The cell that had the keyboard until this click may be drawn after this one
            CommitPending();
            _editId = id;
            const StringView editedKey = document.GetKey(row);
            _editKey.assign(editedKey.data(), editedKey.size());
            _editLanguage = languageId;
            _editForm = form;
            CopyText(_editBuffer, shown);
        }
        ImGui::PopID();
    }

    float StringTableSlot::GetFooterHeight() const {
        const StringTablePanelView& view = _model.GetView();
        size_t lines = 1;
        if (view.hasSelection) {
            lines = kSelectionLines + eastl::min(view.references.size(), kPlaceRows);
        }
        if (!view.leftPlaces.empty()) {
            lines += kLeftPlacesLines + eastl::min(view.leftPlaces.size(), kPlaceRows);
        }
        return static_cast<float>(lines) * ImGui::GetFrameHeightWithSpacing();
    }

}  // namespace BECore
