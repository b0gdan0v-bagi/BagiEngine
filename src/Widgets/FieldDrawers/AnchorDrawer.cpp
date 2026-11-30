#include <Widgets/FieldDrawers/AnchorGrid.h>
#include <Widgets/FieldDrawers/BuiltInFieldDrawers.h>
#include <imgui.h>

namespace BECore {

    namespace {

        constexpr size_t kLabelSize = 128;

        /// A combo whose popup is the anchor grid. It writes the anchor alone: the apply that keeps the element where it is belongs to the "Rect"
        /// inspector, which knows the parent's box
        bool EditAnchor(const FieldDrawerContext& context, UIAnchor& anchor) {
            char label[kLabelSize];
            snprintf(label, sizeof(label), "%.*s##%d", static_cast<int>(context.name.size()), context.name.data(), context.id);
            if (!ImGui::BeginCombo(label, EnumUtils<UIAnchor>::ToString(anchor).data(), ImGuiComboFlags_HeightLargest)) {
                return false;
            }
            UIRectSpec spec;
            spec.anchor = anchor;
            bool changed = false;
            if (const UIAnchorPreset* clicked = DrawAnchorGrid(UIAnchorPresets::Match(spec), AnchorGridCells::Shorthands)) {
                if (const Optional<UIAnchor> picked = AnchorOfPreset(*clicked); picked && *picked != anchor) {
                    anchor = *picked;
                    changed = true;
                }
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndCombo();
            return changed;
        }

    }  // namespace

    void AddAnchorFieldDrawers(FieldDrawerList& drawers) {
        drawers.SetForType<UIAnchor>(EditAnchor);
    }

}  // namespace BECore
