#pragma once

#include <BECore/Reflection/ClassMeta.h>
#include <BECore/Widgets/PanelAssets/PanelElements.h>

namespace BECore::Tests {

    /// The first element of the id @p id in the tree, at any depth; null when there is none
    inline const PanelElement* FindElement(const Vector<IntrusivePtr<PanelElement>>& elements, StringView id) {
        for (const IntrusivePtr<PanelElement>& element : elements) {
            if (element->id == id) {
                return element.Get();
            }
            if (const PanelElement* inner = FindElement(element->elements, id)) {
                return inner;
            }
        }
        return nullptr;
    }

    /// The commands the explicit `PanelMenuItem`s of the tree name, at any depth
    inline void CollectExplicitCommands(const Vector<IntrusivePtr<PanelElement>>& elements, Vector<String>& out) {
        for (const IntrusivePtr<PanelElement>& element : elements) {
            if (const PanelMenuItem* item = element->Cast<PanelMenuItem>()) {
                out.push_back(item->command);
            }
            CollectExplicitCommands(element->elements, out);
        }
    }

}  // namespace BECore::Tests
