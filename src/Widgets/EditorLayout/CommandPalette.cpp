#include "CommandPalette.h"

#include <Widgets/EditorLayout/CommandFilter.h>
#include <Widgets/EditorLayout/EditorControls.h>
#include <Widgets/EditorLayout/PhoneWindowPlacement.h>
#include <imgui.h>

namespace BECore {

    namespace {

        constexpr const char* kPopupId = "##CommandPalette";
        constexpr float kPaletteWidth = 480.0f;
        constexpr float kPaletteListHeight = 240.0f;
        constexpr float kPaletteTopFraction = 0.2f;  // of the viewport height: the popup sits in the upper part, like a search box
        // Longer titles are cut in the list: EditorCommand::title is not null-terminated, ImGui needs a C string
        constexpr size_t kMaxTitleLength = 127;
        constexpr StringView kFixedSuffix = " (fixed)";
        constexpr float kCategoryGapSpacings = 2.0f;  // item spacings between the category tag and the chord

        // Up and Down in a single-line field would otherwise move ImGui's navigation out of it
        int OnQueryKey(ImGuiInputTextCallbackData* data) {
            if (data->EventFlag == ImGuiInputTextFlags_CallbackHistory) {
                int* delta = static_cast<int*>(data->UserData);
                *delta = (data->EventKey == ImGuiKey_UpArrow) ? -1 : 1;
            }
            return 0;
        }

        String ChordText(const EditorCommand& command, const HotkeyMap& hotkeys) {
            String text;
            if (const Optional<KeyChord> chord = hotkeys.GetChord(command.id)) {
                text = ToString(*chord);
                if (!command.rebindable) {
                    text.append(kFixedSuffix.data(), kFixedSuffix.size());
                }
            }
            return text;
        }

    }  // namespace

    PoolString CommandPalette::Draw(const HotkeyMap& hotkeys, Span<const EditorCommand> commands, uint64_t version) {
        if (_openRequested) {
            _openRequested = false;
            _query[0] = '\0';
            _selected = 0;
            _focusQuery = true;
            _fade.Snap(false);
            ImGui::OpenPopup(kPopupId);
        }
        if (!ImGui::IsPopupOpen(kPopupId)) {
            return {};
        }
        _fade.Advance(true, ImGui::GetIO().DeltaTime, kPaletteFadeSeconds);
        const ScopedAlpha alpha(_fade.Alpha());

        const ImGuiViewport* viewport = ImGui::GetMainViewport();
        const ImVec2 anchor(viewport->GetCenter().x, viewport->WorkPos.y + viewport->WorkSize.y * kPaletteTopFraction);
        ImGui::SetNextWindowPos(anchor, ImGuiCond_Appearing, ImVec2(0.5f, 0.0f));
        ImGui::SetNextWindowSize(ImVec2(PhonePopupWidth(kPaletteWidth), 0.0f));
        ConstrainNextPopup();
        constexpr ImGuiWindowFlags flags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings;
        if (!ImGui::BeginPopup(kPopupId, flags)) {
            return {};
        }
        if (_focusQuery) {
            _focusQuery = false;
            ImGui::SetKeyboardFocusHere();
        }
        int move = 0;
        ImGui::SetNextItemWidth(-1.0f);
        if (ImGui::InputTextWithHint("##query", "Type a command", _query, sizeof(_query), ImGuiInputTextFlags_CallbackHistory, OnQueryKey, &move)) {
            _selected = 0;
        }

        // The matcher compares only the list's memory and size
        if (version != _commandsVersion) {
            _commandsVersion = version;
            _matches.Invalidate();
        }
        if (_matches.Update(_query, commands)) {
            _chordTexts.clear();
            for (const EditorCommand* match : _matches.GetMatches()) {
                _chordTexts.push_back(ChordText(*match, hotkeys));
            }
        }
        const Vector<const EditorCommand*>& matches = _matches.GetMatches();
        const int count = static_cast<int>(matches.size());
        _selected = MoveSelection(_selected, move, count);

        PoolString chosen;
        const bool enterPressed = ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false);
        if (enterPressed && count > 0) {
            chosen = matches[static_cast<size_t>(_selected)]->id;
        }

        if (ImGui::BeginChild("##list", ImVec2(0.0f, PhonePopupHeight(kPaletteListHeight)))) {
            if (count == 0) {
                ImGui::TextDisabled("No command matches");
            }
            const float rowWidth = ImGui::GetContentRegionAvail().x;
            for (int row = 0; row < count; ++row) {
                const EditorCommand& command = *matches[static_cast<size_t>(row)];
                const ImVec2 rowStart = ImGui::GetCursorScreenPos();
                char title[kMaxTitleLength + 1];
                const size_t titleLength = std::min(command.title.size(), kMaxTitleLength);
                std::memcpy(title, command.title.data(), titleLength);
                title[titleLength] = '\0';
                ImGui::PushID(row);
                if (ImGui::Selectable(title, row == _selected)) {
                    chosen = command.id;
                }
                ImGui::PopID();
                if (row == _selected && move != 0) {
                    ImGui::SetScrollHereY();
                }

                // Right-aligned: the chord at the edge, the category tag left of it (at the edge when there is no chord)
                const String& chordText = _chordTexts[static_cast<size_t>(row)];
                const ImGuiStyle& style = ImGui::GetStyle();
                const ImU32 mutedColor = ImGui::GetColorU32(ImGuiCol_TextDisabled);
                float rightEdge = rowStart.x + rowWidth - style.ItemSpacing.x;
                if (!chordText.empty()) {
                    const float textWidth = ImGui::CalcTextSize(chordText.c_str()).x;
                    ImGui::GetWindowDrawList()->AddText(ImVec2(rightEdge - textWidth, rowStart.y), mutedColor, chordText.c_str());
                    rightEdge -= textWidth + style.ItemSpacing.x * kCategoryGapSpacings;
                }
                const StringView category = EditorCommandCategoryTitle(command.category);
                const char* categoryEnd = category.data() + category.size();
                const float categoryWidth = ImGui::CalcTextSize(category.data(), categoryEnd).x;
                ImGui::GetWindowDrawList()->AddText(ImVec2(rightEdge - categoryWidth, rowStart.y), mutedColor, category.data(), categoryEnd);
            }
        }
        ImGui::EndChild();

        if (!chosen.Empty()) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
        return chosen;
    }

}  // namespace BECore
