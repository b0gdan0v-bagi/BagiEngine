#pragma once

#include <BECore/Types/Types.h>

struct ImVec4;

namespace BECore {

    /// A wrapped line in @p color. Inside a window
    void DrawAssetLine(const ImVec4& color, StringView text);

    /// A wrapped line in the warning colour: what an inspector says in place of what it cannot show. Inside a window
    void DrawAssetWarning(StringView text);

    /// A child list as high as its rows, scrolling past @p lines of text; end it with `ImGui::EndChild`, whatever this returns. Inside a window
    bool BeginAssetList(const char* id, float lines);

}  // namespace BECore
