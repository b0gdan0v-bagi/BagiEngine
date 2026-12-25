#include <Widgets/FieldDrawers/FieldDrawers.h>

#include <EASTL/algorithm.h>
#include <Widgets/SceneEditor/FieldTooltips.h>
#include <cfloat>
#include <imgui.h>
#include <imgui_internal.h>

namespace BECore {

    namespace {

        /// How much of the free width the column of the names takes
        constexpr float kNameColumnShare = 0.35f;

        int& NamesOnLeftDepth() {
            static int depth = 0;
            return depth;
        }

    }  // namespace

    ScopedNamesOnLeft::ScopedNamesOnLeft() {
        ++NamesOnLeftDepth();
    }

    ScopedNamesOnLeft::~ScopedNamesOnLeft() {
        --NamesOnLeftDepth();
    }

    bool AreNamesOnLeft() {
        return NamesOnLeftDepth() > 0;
    }

    void BeginNamedValue(StringView name, float trailing, const char* tooltip) {
        const ImGuiStyle& style = ImGui::GetStyle();
        const float width = eastl::max(ImGui::GetContentRegionAvail().x * kNameColumnShare - style.ItemInnerSpacing.x, 1.0f);
        const ImVec2 corner = ImGui::GetCursorScreenPos();
        ImGui::Dummy(ImVec2(width, ImGui::GetFrameHeight()));
        // ImGui takes no null text, which an empty view may hold
        if (!name.empty()) {
            const ImVec2 textMin(corner.x, corner.y + style.FramePadding.y);
            const ImVec2 textMax(corner.x + width, textMin.y + ImGui::GetFontSize());
            ImGui::RenderTextEllipsis(ImGui::GetWindowDrawList(), textMin, textMax, textMax.x, name.data(), name.data() + name.size(), nullptr);
        }
        ShowNameTooltip(name, width, tooltip);
        ImGui::SameLine(0.0f, style.ItemInnerSpacing.x);
        ImGui::SetNextItemWidth(-(trailing + FLT_MIN));
    }

    void ShowNameTooltip(StringView name, float width, const char* tooltip) {
        if (!name.empty() && ImGui::CalcTextSize(name.data(), name.data() + name.size()).x > width) {
            ImGui::SetItemTooltip("%.*s", static_cast<int>(name.size()), name.data());
        }
        WrappedItemTooltip(tooltip);
    }

    const char* BeginNamedLabel(const char* hidden, const char* tooltip) {
        const char* const label = hidden + 2;
        if (!AreNamesOnLeft()) {
            return label;
        }
        BeginNamedValue(StringView(label, static_cast<size_t>(ImGui::FindRenderedTextEnd(label) - label)), 0.0f, tooltip);
        return hidden;
    }

}  // namespace BECore
