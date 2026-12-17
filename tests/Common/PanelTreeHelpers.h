#pragma once

#include <BECore/Reflection/ClassMeta.h>
#include <BECore/Widgets/PanelAssets/PanelElements.h>

namespace BECore::Tests {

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
