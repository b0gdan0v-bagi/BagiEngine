#include <Widgets/FieldDrawers/AssetPicker.h>
#include <Widgets/FieldDrawers/BuiltInFieldDrawers.h>
#include <Widgets/FieldDrawers/PickerParts.h>

namespace BECore {

    namespace {

        constexpr const char* kSpriteDrawerName = "sprite";

        /// The sprite picker and the name as free text: a sprite may not be in the library yet
        bool EditSprite(const FieldDrawerContext& context, PoolString& value) {
            const Optional<PoolString> name =
                DrawPickedNameField(context, value.ToStringView(), !context.attributes.readOnly, [&value](const char* id) { return DrawSpritePicker(id, value.ToStringView()); });
            if (!name) {
                return false;
            }
            value = *name;
            return true;
        }

    }  // namespace

    void AddSpriteFieldDrawers(FieldDrawerList& drawers) {
        drawers.SetForName<PoolString>(kSpriteDrawerName, EditSprite);
    }

}  // namespace BECore
