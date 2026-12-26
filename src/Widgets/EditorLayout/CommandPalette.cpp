#include "CommandPalette.h"

#include <Widgets/EditorLayout/CommandFilter.h>
#include <Widgets/EditorLayout/EditorControls.h>
#include <Widgets/EditorLayout/PhoneWindowPlacement.h>
#include <cstdio>
#include <imgui.h>

namespace BECore {

    namespace {

        constexpr const char* kPopupId = "##CommandPalette";
        constexpr float kPaletteWidth = 560.0f;
        constexpr float kPaletteListHeight = 320.0f;
        constexpr float kPaletteTopFraction = 0.2f;  // of the viewport height: without a field the popup sits in the upper part, like a search box
        constexpr float kIconWidthInEm = 1.6f;
        constexpr size_t kLeftOverTextSize = 64;

        // Up and Down in a single-line field would otherwise move ImGui's navigation out of it
        int OnQueryKey(ImGuiInputTextCallbackData* data) {
            if (data->EventFlag == ImGuiInputTextFlags_CallbackHistory) {
                int* delta = static_cast<int*>(data->UserData);
                *delta = (data->EventKey == ImGuiKey_UpArrow) ? -1 : 1;
            }
            return 0;
        }

        const char* KindWord(FindKind kind) {
            switch (kind) {
                case FindKind::Panel:
                    return "Panel";
                case FindKind::Scene:
                    return "Scene";
                case FindKind::Command:
                    return "Command";
                case FindKind::Node:
                    return "Node";
                case FindKind::File:
                    return "File";
            }
            return "";
        }

        /// The icon, the title, the detail and the kind of @p row, over the item that was just made at @p start
        void DrawRowTexts(const FindRow& row, ImVec2 start, float width) {
            const ImGuiStyle& style = ImGui::GetStyle();
            ImDrawList* const drawList = ImGui::GetWindowDrawList();
            const ImU32 textColor = ImGui::GetColorU32(ImGuiCol_Text);
            const ImU32 mutedColor = ImGui::GetColorU32(ImGuiCol_TextDisabled);
            const float height = ImGui::GetTextLineHeight();

            const char* const kind = KindWord(row.key.kind);
            const float kindLeft = start.x + width - style.ItemSpacing.x - ImGui::CalcTextSize(kind).x;
            drawList->AddText(ImVec2(kindLeft, start.y), mutedColor, kind);

            drawList->AddText(start, textColor, row.icon);
            const float titleLeft = start.x + ImGui::GetFontSize() * kIconWidthInEm;
            drawList->PushClipRect(ImVec2(titleLeft, start.y), ImVec2(kindLeft - style.ItemSpacing.x, start.y + height), true);
            drawList->AddText(ImVec2(titleLeft, start.y), textColor, row.title.data());
            if (!row.detail.empty()) {
                const float detailLeft = titleLeft + ImGui::CalcTextSize(row.title.data()).x + style.ItemSpacing.x * 2.0f;
                drawList->AddText(ImVec2(detailLeft, start.y), mutedColor, row.detail.data(), row.detail.data() + row.detail.size());
            }
            drawList->PopClipRect();
        }

        /// The last of @p rows of @p kind, or -1
        int LastOfKind(Span<const FindRow> rows, FindKind kind) {
            for (int row = static_cast<int>(rows.size()) - 1; row >= 0; --row) {
                if (rows[static_cast<size_t>(row)].key.kind == kind) {
                    return row;
                }
            }
            return -1;
        }

        void DrawLeftOver(size_t count, const char* things) {
            char text[kLeftOverTextSize];
            snprintf(text, sizeof(text), "%zu more %s", count, things);
            ImGui::TextDisabled("%s", text);
        }

    }  // namespace

    Optional<FindKey> CommandPalette::Draw(FunctionRef<FindSources()> gather, uint64_t version, const Optional<FindFieldRect>& field) {
        const bool opening = _openRequested;
        if (opening) {
            _openRequested = false;
            _query[0] = '\0';
            _picked.reset();
            _focusQuery = true;
            _fade.Snap(false);
            ImGui::OpenPopup(kPopupId);
        }
        if (!ImGui::IsPopupOpen(kPopupId)) {
            return std::nullopt;
        }
        // The snapshot holds the commands as they were, so another list of them is taken anew
        if (opening || version != _commandsVersion) {
            _commandsVersion = version;
            _model.Open(gather());
        }
        _fade.Advance(true, ImGui::GetIO().DeltaTime, kPaletteFadeSeconds);
        const ScopedAlpha alpha(_fade.Alpha());

        float width = kPaletteWidth;
        if (field) {
            width = eastl::max(width, field->width);
            ImGui::SetNextWindowPos(ImVec2(field->min.x + field->width * 0.5f, field->min.y), ImGuiCond_Appearing, ImVec2(0.5f, 0.0f));
        } else {
            const ImGuiViewport* viewport = ImGui::GetMainViewport();
            const ImVec2 anchor(viewport->GetCenter().x, viewport->WorkPos.y + viewport->WorkSize.y * kPaletteTopFraction);
            ImGui::SetNextWindowPos(anchor, ImGuiCond_Appearing, ImVec2(0.5f, 0.0f));
        }
        ImGui::SetNextWindowSize(ImVec2(PhonePopupWidth(width), 0.0f));
        ConstrainNextPopup();
        constexpr ImGuiWindowFlags flags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings;
        if (!ImGui::BeginPopup(kPopupId, flags)) {
            return std::nullopt;
        }
        if (_focusQuery) {
            _focusQuery = false;
            ImGui::SetKeyboardFocusHere();
        }
        int move = 0;
        ImGui::SetNextItemWidth(-1.0f);
        if (ImGui::InputTextWithHint("##query", "Find a file, node, scene or command", _query, sizeof(_query), ImGuiInputTextFlags_CallbackHistory, OnQueryKey, &move)) {
            _picked.reset();
        }

        UpdateRows();
        const Span<const FindRow> rows = _model.GetRows();
        const int count = static_cast<int>(rows.size());
        if (move != 0 && count > 0) {
            if (_selected < 0) {
                _selected = move > 0 ? 0 : count - 1;
            } else {
                _selected = MoveSelection(_selected, move, count);
            }
            _picked = rows[static_cast<size_t>(_selected)].key;
        }

        int chosenRow = -1;
        if (ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false)) {
            chosenRow = _selected;
            if (chosenRow < 0) {
                _focusQuery = true;  // Enter has left the field, and nothing was chosen
            }
        }

        if (ImGui::BeginChild("##list", ImVec2(0.0f, PhonePopupHeight(kPaletteListHeight)))) {
            if (const int clicked = DrawRows(move != 0); clicked >= 0) {
                chosenRow = clicked;
            }
        }
        ImGui::EndChild();

        Optional<FindKey> chosen;
        if (chosenRow >= 0 && chosenRow < count) {
            const FindRow& row = rows[static_cast<size_t>(chosenRow)];
            chosen = row.key;
            _model.NoteChosen(row);
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
        return chosen;
    }

    void CommandPalette::UpdateRows() {
        if (!_model.Update(StringView(_query))) {
            return;
        }
        const Span<const FindRow> rows = _model.GetRows();
        _selected = rows.empty() || rows[0].ending ? -1 : 0;
        if (!_picked) {
            return;
        }
        for (size_t row = 0; row < rows.size(); ++row) {
            if (rows[row].key == *_picked) {
                _selected = static_cast<int>(row);
                return;
            }
        }
    }

    int CommandPalette::DrawRows(bool scrollToSelected) const {
        const Span<const FindRow> rows = _model.GetRows();
        if (rows.empty()) {
            ImGui::TextDisabled("Nothing matches");
        }
        const size_t moreFiles = _model.GetLeftOver(FindKind::File);
        const size_t moreNodes = _model.GetLeftOver(FindKind::Node);
        const int lastFile = moreFiles > 0 ? LastOfKind(rows, FindKind::File) : -1;
        const int lastNode = moreNodes > 0 ? LastOfKind(rows, FindKind::Node) : -1;

        int clicked = -1;
        const float width = ImGui::GetContentRegionAvail().x;
        for (int row = 0; row < static_cast<int>(rows.size()); ++row) {
            const FindRow& found = rows[static_cast<size_t>(row)];
            const ImVec2 start = ImGui::GetCursorScreenPos();
            ImGui::PushID(row);
            // The label is exactly the title, which is what the control API finds a row by; the row is drawn over it
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
            if (ImGui::Selectable(found.title.data(), row == _selected)) {
                clicked = row;
            }
            ImGui::PopStyleColor();
            ImGui::PopID();
            if (row == _selected && scrollToSelected) {
                ImGui::SetScrollHereY();
            }
            if (ImGui::IsItemVisible()) {
                DrawRowTexts(found, start, width);
            }
            if (row == lastFile) {
                DrawLeftOver(moreFiles, "files");
            }
            if (row == lastNode) {
                DrawLeftOver(moreNodes, "nodes");
            }
        }
        return clicked;
    }

}  // namespace BECore
