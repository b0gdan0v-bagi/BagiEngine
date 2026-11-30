#include "AnchorGrid.h"

#include <imgui.h>

namespace BECore {

    namespace {

        constexpr float kCell = 30.0f;
        constexpr float kDotPad = 5.0f;  // a point anchor is drawn as a square of this side
        constexpr float kInset = 4.0f;
        constexpr ImU32 kCellColor = IM_COL32(60, 60, 66, 255);
        constexpr ImU32 kCellCurrentColor = IM_COL32(60, 90, 140, 255);
        constexpr ImU32 kCellHoverColor = IM_COL32(80, 80, 90, 255);
        constexpr ImU32 kCellFrameColor = IM_COL32(150, 150, 160, 255);
        constexpr ImU32 kCellAnchorColor = IM_COL32(240, 200, 80, 255);

        void DrawCell(ImDrawList& draw, const ImVec2& origin, const UIAnchorPreset& preset, bool current, bool hovered) {
            const ImVec2 end(origin.x + kCell, origin.y + kCell);
            draw.AddRectFilled(origin, end, current ? kCellCurrentColor : hovered ? kCellHoverColor : kCellColor);
            const float inner = kCell - 2.0f * kInset;
            const ImVec2 frameMin(origin.x + kInset, origin.y + kInset);
            draw.AddRect(frameMin, ImVec2(frameMin.x + inner, frameMin.y + inner), kCellFrameColor);

            // The anchors as a box: a point is a small square, a stretched axis a bar from min to max
            auto axis = [&](float lo, float hi, float start) {
                const float a = start + inner * lo;
                const float b = start + inner * hi;
                return lo == hi ? Pair<float, float>{a - kDotPad * 0.5f, a + kDotPad * 0.5f} : Pair<float, float>{a, b};
            };
            const auto [x0, x1] = axis(preset.anchorMin.x, preset.anchorMax.x, frameMin.x);
            const auto [y0, y1] = axis(preset.anchorMin.y, preset.anchorMax.y, frameMin.y);
            draw.AddRectFilled(ImVec2(x0, y0), ImVec2(x1, y1), kCellAnchorColor);
        }

    }  // namespace

    Optional<UIAnchor> AnchorOfPreset(const UIAnchorPreset& preset) {
        for (const UIAnchor anchor : EnumUtils<UIAnchor>::Values()) {
            UIRectSpec named;
            named.anchor = anchor;
            if (UIAnchorPresets::Match(named) == &preset) {
                return anchor;
            }
        }
        return {};
    }

    const UIAnchorPreset* DrawAnchorGrid(const UIAnchorPreset* current, AnchorGridCells cells) {
        const UIAnchorPreset* clicked = nullptr;
        ImDrawList* draw = ImGui::GetWindowDrawList();
        for (size_t row = 0; row < UIAnchorPresets::kRows; ++row) {
            for (size_t column = 0; column < UIAnchorPresets::kColumns; ++column) {
                const UIAnchorPreset& preset = UIAnchorPresets::At(row, column);
                if (cells == AnchorGridCells::Shorthands && !AnchorOfPreset(preset)) {
                    ImGui::Dummy(ImVec2(kCell, kCell));
                } else {
                    ImGui::PushID(static_cast<int>(row * UIAnchorPresets::kColumns + column));
                    const ImVec2 origin = ImGui::GetCursorScreenPos();
                    if (ImGui::InvisibleButton("##preset", ImVec2(kCell, kCell))) {
                        clicked = &preset;
                    }
                    DrawCell(*draw, origin, preset, current == &preset, ImGui::IsItemHovered());
                    if (ImGui::IsItemHovered()) {
                        ImGui::SetTooltip("%s", UIAnchorPresets::Name(preset));
                    }
                    ImGui::PopID();
                }
                if (column + 1 < UIAnchorPresets::kColumns) {
                    ImGui::SameLine();
                }
            }
        }
        return clicked;
    }

}  // namespace BECore
