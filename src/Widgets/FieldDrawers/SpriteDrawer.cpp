#include <Widgets/FieldDrawers/AssetPicker.h>
#include <Widgets/FieldDrawers/BuiltInFieldDrawers.h>
#include <cstdio>
#include <imgui.h>

namespace BECore {

    namespace {

        constexpr const char* kSpriteDrawerName = "sprite";
        constexpr size_t kLabelSize = 128;
        constexpr size_t kTextSize = 256;

        /// The sprite picker and the name as free text: a sprite may not be in the library yet
        bool EditSprite(const FieldDrawerContext& context, PoolString& value) {
            bool changed = false;
            if (!context.attributes.readOnly) {
                char id[kLabelSize];
                snprintf(id, sizeof(id), "%.*s_pick%d", static_cast<int>(context.name.size()), context.name.data(), context.id);
                const float width = ImGui::CalcItemWidth();
                if (const Optional<PoolString> picked = DrawSpritePicker(id, value.ToStringView())) {
                    value = *picked;
                    changed = true;
                }
                ContinueFieldAfterPicker(width);
            }
            char label[kLabelSize];
            snprintf(label, sizeof(label), "%.*s##%d", static_cast<int>(context.name.size()), context.name.data(), context.id);
            const StringView name = value.ToStringView();
            char text[kTextSize];
            snprintf(text, sizeof(text), "%.*s", static_cast<int>(name.size()), name.data());
            if (ImGui::InputText(label, text, sizeof(text))) {
                value = PoolString::Intern(StringView(text));
                changed = true;
            }
            return changed;
        }

    }  // namespace

    void AddSpriteFieldDrawers(FieldDrawerList& drawers) {
        drawers.SetForName<PoolString>(kSpriteDrawerName, EditSprite);
    }

}  // namespace BECore
