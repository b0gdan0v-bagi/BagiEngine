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

    bool FindPathOfElement(const UIElement& root, const UIElement& searched, UIElementPath& path) {
        for (size_t i = 0; i < root.children.size(); ++i) {
            const UIElement* const child = root.children[i].Get();
            if (child == nullptr) {
                continue;
            }
            path.push_back(static_cast<uint32_t>(i));
            if (child == &searched || FindPathOfElement(*child, searched, path)) {
                return true;
            }
            path.pop_back();
        }
        return false;
    }

}  // namespace BECore
