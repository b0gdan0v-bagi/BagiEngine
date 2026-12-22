#include "UIElementDefaults.h"

#include <BECore/Reflection/XmlFieldDiff.h>
#include <BECore/Reflection/XmlSerializer.h>
#include <BECore/UI/UIComponent.h>
#include <BECore/UI/UIElement.h>

namespace BECore {

    namespace {

        constexpr const char* kChildrenField = "children";
        constexpr const char* kComponentsField = "components";
        constexpr const char* kEnabledAttribute = "enabled";

        /// What a factory-made object of each class writes; a null entry is a class the factory cannot create. One per call, so each is made once
        using FreshForms = HashMap<String, UniquePtr<XmlSerializer>>;

        struct Defaults {
            FreshForms elements;
            FreshForms components;
        };

        template <typename Base>
        pugi::xml_node FreshFields(const char* type, FreshForms& forms) {
            auto found = forms.find(String(type));
            if (found == forms.end()) {
                UniquePtr<XmlSerializer> written;
                if (const IntrusivePtr<Base> fresh = AbstractFactory<Base>::GetInstance().Create(StringView{type})) {
                    written = MakeUnique<XmlSerializer>();
                    fresh->Serialize(*written);
                }
                found = forms.emplace(String(type), eastl::move(written)).first;
            }
            return found->second ? found->second->GetRootNode() : pugi::xml_node{};
        }

        template <typename Base>
        void DropOwnDefaults(pugi::xml_node object, FreshForms& forms) {
            // The list that holds the object writes it, not the object's own Serialize
            if (object.attribute(kEnabledAttribute).as_bool()) {
                object.remove_attribute(kEnabledAttribute);
            }
            const pugi::xml_node fresh = FreshFields<Base>(object.attribute("type").value(), forms);
            if (!fresh) {
                return;
            }
            for (const String& name : XmlFieldDiff::FieldNames(object, {})) {
                const bool identity = name == "type" || name == "name";
                if (!identity && XmlFieldDiff::ReadField(object, name.c_str()) == XmlFieldDiff::ReadField(fresh, name.c_str())) {
                    object.remove_attribute(name.c_str());
                    while (object.remove_child(name.c_str())) {
                    }
                }
            }
        }

        void DropElementDefaults(pugi::xml_node element, Defaults& defaults) {
            DropOwnDefaults<UIElement>(element, defaults.elements);
            for (const pugi::xml_node child : element.child(kChildrenField).children()) {
                DropElementDefaults(child, defaults);
            }
            for (const pugi::xml_node component : element.child(kComponentsField).children()) {
                DropOwnDefaults<UIComponent>(component, defaults.components);
            }
        }

    }  // namespace

    void DropDefaultElementFields(pugi::xml_node element) {
        Defaults defaults;
        DropElementDefaults(element, defaults);
    }

    void DropDefaultComponentFields(pugi::xml_node component) {
        FreshForms forms;
        DropOwnDefaults<UIComponent>(component, forms);
    }

}  // namespace BECore
