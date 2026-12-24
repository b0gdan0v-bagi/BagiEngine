#pragma once

#include <BECore/Types/Types.h>
#include <cstddef>

struct ImVec4;

namespace BECore {

    /// A name from a file may be of any length; this much of it is in a label
    inline constexpr size_t kAssetNameInLabel = 96;
    /// Room in a label for what stands behind the name, `" (<seconds> s)###clip"` the longest
    inline constexpr size_t kAssetLabelSuffixRoom = 32;
    inline constexpr size_t kAssetLabelCapacity = kAssetNameInLabel + kAssetLabelSuffixRoom;

    /// The length of @p name cut to what a label holds, for a `%.*s`
    int AssetNameLength(StringView name);

    /// A wrapped line in @p color. Inside a window
    void DrawAssetLine(const ImVec4& color, StringView text);

    /// A wrapped line in the warning colour: what an inspector says in place of what it cannot show. Inside a window
    void DrawAssetWarning(StringView text);

    /// A child list as high as its rows, scrolling past @p lines of text; end it with `ImGui::EndChild`, whatever this returns. Inside a window
    bool BeginAssetList(const char* id, float lines);

}  // namespace BECore
