#include <BECore/UI/UIColor.h>
#include <EASTL/algorithm.h>
#include <Widgets/FieldDrawers/BuiltInFieldDrawers.h>
#include <Widgets/ImGuiFonts.h>
#include <imgui.h>

namespace BECore {

    namespace {

        constexpr size_t kLabelSize = 128;
        constexpr float kChannelMax = 255.0f;
        /// The four channels as whole numbers whatever the widget's context menu was last set to, and the alpha in the swatch and the picker. The
        /// name is written apart, since ImGui draws a label in the mono font of the numbers
        constexpr ImGuiColorEditFlags kColorFlags =
            ImGuiColorEditFlags_DisplayRGB | ImGuiColorEditFlags_Uint8 | ImGuiColorEditFlags_AlphaBar | ImGuiColorEditFlags_AlphaPreviewHalf | ImGuiColorEditFlags_NoLabel;

        float ToUnit(unsigned char channel) {
            return static_cast<float>(channel) / kChannelMax;
        }

        unsigned char ToChannel(float unit) {
            return static_cast<unsigned char>(eastl::clamp(unit, 0.0f, 1.0f) * kChannelMax + 0.5f);
        }

        bool EditColor(const FieldDrawerContext& context, Color& color) {
            float units[] = {ToUnit(color.r), ToUnit(color.g), ToUnit(color.b), ToUnit(color.a)};
            // The picker, which opens over the swatch, takes its title from the label
            char label[kLabelSize];
            snprintf(label, sizeof(label), "%.*s##%d", static_cast<int>(context.name.size()), context.name.data(), context.id);
            bool edited = false;
            {
                const ScopedMonoFont mono;
                edited = ImGui::ColorEdit4(label, units, kColorFlags);
            }
            ImGui::SameLine(0.0f, ImGui::GetStyle().ItemInnerSpacing.x);
            ImGui::TextUnformatted(context.name.data(), context.name.data() + context.name.size());
            if (!edited) {
                return false;
            }
            const Color next{ToChannel(units[0]), ToChannel(units[1]), ToChannel(units[2]), ToChannel(units[3])};
            // The picker moves in finer steps than a channel holds
            if (ColorsEqual(next, color)) {
                return false;
            }
            color = next;
            return true;
        }

        bool EditUIColor(const FieldDrawerContext& context, UIColor& color) {
            const bool changed = EditColor(context, color);
            // The rule of UIColor::VisitProperties: an edited colour is a literal one, or the theme would overwrite it at the next draw
            if (changed) {
                color.token = PoolString{};
            }
            if (color.HasToken()) {
                ImGui::SameLine(0.0f, ImGui::GetStyle().ItemInnerSpacing.x);
                ImGui::TextDisabled("@%s", color.token.CStr());
            }
            return changed;
        }

    }  // namespace

    void AddColorFieldDrawers(FieldDrawerList& drawers) {
        drawers.SetForType<Color>(EditColor);
        drawers.SetForType<UIColor>(EditUIColor);
    }

}  // namespace BECore
