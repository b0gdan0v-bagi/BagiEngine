#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <cstdint>
#include <imgui.h>

namespace BECore {

    class ControlClient;
    struct AgentChangeRow;

    /// Whose bar a row carries. The person's selection stands at the left edge and what a client changed at the right, so the two differ without colour
    CORE_ENUM(RowMark, uint8_t, Selection, Agent)

    /// A narrow bar from @p top to @p bottom (screen coordinates) at the edge of what is being drawn into, a panel or a column of a table: violet at the
    /// left for Selection, teal at the right for Agent. Needs a frame in progress
    void DrawRowMark(RowMark mark, float top, float bottom);

    /// A translucent fill of the agent's colour over the last ImGui item, as strong as @p alpha (TouchHighlights) says; nothing for 0. Needs a frame in progress
    void FillItemWithTouchFlash(float alpha);

    /// The same over the rect from @p min to @p max in screen coordinates
    void FillRectWithTouchFlash(const ImVec2& min, const ImVec2& max, float alpha);

    /// The line "changed: <client>" of a mark, in the agent's colour, @p field in its tooltip. @p prefix is drawn before it, for a line that does not stand under its field.
    /// All three texts are drawn unformatted. Allocates nothing
    void DrawTouchMark(const ControlClient& client, StringView field, StringView prefix = {});

    /// The line of a pending change of AgentChanges, in the agent's colour: "was <value>" of a written value, else what came of the thing. @p prefix is drawn
    /// before it, the field path is in its tooltip. All texts are drawn unformatted. Allocates nothing
    void DrawPendingMark(const AgentChangeRow& row, StringView prefix = {});

}  // namespace BECore
