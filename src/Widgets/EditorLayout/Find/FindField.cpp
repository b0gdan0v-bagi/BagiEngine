#include "FindField.h"

#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/EditorControls.h>
#include <Widgets/EditorLayout/HotkeyMap.h>
#include <Widgets/Icons/IconsLucide.h>

namespace BECore {

    namespace {

        constexpr const char* kLabel = ICON_LC_SEARCH " Find a file, node or scene###findField";
        constexpr float kWidthInEm = 26.0f;
        constexpr float kMaxBarShare = 0.3f;  // of the bar, so that a narrow window keeps the buttons beside it

        String ChordOfSearch(const HotkeyMap& hotkeys) {
            const PoolString id(EditorCommandIds::kViewCommandPalette);
            const EditorCommand* const command = FindEditorCommand(id);
            Optional<KeyChord> chord = command != nullptr ? command->extraChord : std::nullopt;
            const PoolString holder = chord ? hotkeys.Find(*chord) : PoolString{};
            if (!chord || (!holder.Empty() && holder != id)) {
                chord = hotkeys.GetChord(id);
            }
            return chord ? ToString(*chord) : String{};
        }

    }  // namespace

    void FindField::Draw(const HotkeyMap& hotkeys) {
        if (_chordRevision != hotkeys.Revision()) {
            _chordRevision = hotkeys.Revision();
            _chord = ChordOfSearch(hotkeys);
        }
        const ImGuiStyle& style = ImGui::GetStyle();
        const float width = eastl::min(ImGui::GetFontSize() * kWidthInEm, ImGui::GetWindowWidth() * kMaxBarShare);

        ImGui::PushStyleVar(ImGuiStyleVar_ButtonTextAlign, ImVec2(0.0f, 0.5f));
        ImGui::PushStyleColor(ImGuiCol_Button, style.Colors[ImGuiCol_FrameBg]);
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, style.Colors[ImGuiCol_FrameBgHovered]);
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, style.Colors[ImGuiCol_FrameBgActive]);
        ImGui::PushStyleColor(ImGuiCol_Text, style.Colors[ImGuiCol_TextDisabled]);
        const bool pressed = BlendedButton(kLabel, width);
        ImGui::PopStyleColor(4);
        ImGui::PopStyleVar();
        ImGui::SetItemTooltip("Find a panel, a scene, a file, a node or a command");

        const ImVec2 min = ImGui::GetItemRectMin();
        const float drawnWidth = ImGui::GetItemRectSize().x;
        _rect = FindFieldRect{min, drawnWidth};
        _drawnFrame = ImGui::GetFrameCount();

        const float chordWidth = ImGui::CalcTextSize(_chord.c_str()).x;
        const float wordsWidth = ImGui::CalcTextSize(kLabel, nullptr, true).x;
        if (!_chord.empty() && wordsWidth + chordWidth + style.FramePadding.x * 2.0f + style.ItemSpacing.x <= drawnWidth) {
            ImGui::GetWindowDrawList()->AddText(ImVec2(min.x + drawnWidth - style.FramePadding.x - chordWidth, min.y + style.FramePadding.y), ImGui::GetColorU32(ImGuiCol_TextDisabled),
                                                _chord.c_str());
        }

        if (pressed) {
            EditorCommandEvent::Emit(EditorCommandIds::kViewCommandPalette);
        }
    }

    Optional<FindFieldRect> FindField::GetRect() const {
        return _drawnFrame == ImGui::GetFrameCount() ? Optional<FindFieldRect>(_rect) : std::nullopt;
    }

}  // namespace BECore
