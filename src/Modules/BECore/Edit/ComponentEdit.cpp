#include "ComponentEdit.h"

#include <BECore/UI/UIElement.h>

namespace BECore {

    UIElement* FindElementAt(UIElement& root, const UIElementPath& path) {
        UIElement* element = &root;
        for (const uint32_t index : path) {
            if (index >= element->children.size() || !element->children[index]) {
                return nullptr;
            }
            element = element->children[index].Get();
        }
        return element;
    }

    void* FieldOwner(const TypedRef& object, const FieldRef& field) {
        return static_cast<char*>(object.object) + field.offset - field.field->offset;
    }

}  // namespace BECore
