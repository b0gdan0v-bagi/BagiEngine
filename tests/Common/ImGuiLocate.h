#pragma once

#include <BECore/Input/ImGuiItemIndex.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/FunctionRef.h>
#include <cfloat>
#include <imgui.h>
#include <imgui_internal.h>

namespace BECore::Tests {

    /**
     * @brief Where the mouse is over a control, found by moving it over the screen.
     *
     * The grid starts at @p from, advances by @p step, stays below @p to and is read row by row.
     *
     * @param id the control; 0 means any
     * @param frame runs the frames after which ImGui knows what the mouse is over
     * @return the first grid point over the control (the mouse is left there); none when no point is
     */
    inline Optional<ImVec2> LocateImGuiItem(ImGuiID id, ImVec2 from, ImVec2 to, float step, FunctionRef<void()> frame) {
        const auto sweep = [&](const ImRect& area) -> Optional<ImVec2> {
            ImGuiIO& io = ImGui::GetIO();
            for (float y = from.y; y < to.y; y += step) {
                if (y < area.Min.y || y >= area.Max.y) {
                    continue;
                }
                for (float x = from.x; x < to.x; x += step) {
                    if (x < area.Min.x || x >= area.Max.x) {
                        continue;
                    }
                    io.AddMousePosEvent(x, y);
                    frame();
                    const ImGuiID hovered = ImGui::GetCurrentContext()->HoveredId;
                    if (id == 0 ? hovered != 0 : hovered == id) {
                        return ImVec2(x, y);
                    }
                }
            }
            return std::nullopt;
        };

        // Only the points around the rect the item was drawn with are tried first. A context has one item index, so an armed one is left alone
        ImGuiContext& context = *ImGui::GetCurrentContext();
        if (id != 0 && !context.TestEngineHookItems) {
            ImGuiItemIndex index;
            index.Arm(context);
            frame();
            ImRect area(FLT_MAX, FLT_MAX, -FLT_MAX, -FLT_MAX);
            for (const ImGuiItemRecord& record : index.Items()) {
                if (record.id == id) {
                    area.Add(ImRect(record.minX, record.minY, record.maxX, record.maxY));
                }
            }
            index.Disarm();
            if (!area.IsInverted()) {
                // The hover area of some controls reaches past their rect
                area.Expand(step);
                if (const Optional<ImVec2> point = sweep(area)) {
                    return point;
                }
            }
        }
        // The whole grid: some controls exist only while the mouse is near them, and "not found" must mean no point at all
        return sweep(ImRect(-FLT_MAX, -FLT_MAX, FLT_MAX, FLT_MAX));
    }

}  // namespace BECore::Tests
