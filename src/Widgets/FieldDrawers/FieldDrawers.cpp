#include "FieldDrawers.h"

#include <EASTL/algorithm.h>

namespace BECore {

    namespace {

        struct Drawer {
            FieldTypeId type;
            String name;  ///< empty: the drawer of the type
            ErasedFieldDrawer draw;
        };

        // A function-local static: registrations come from static initializers of other files
        Vector<Drawer>& Registered() {
            static Vector<Drawer> drawers;
            return drawers;
        }

        Drawer* FindExact(Vector<Drawer>& drawers, FieldTypeId type, StringView name) {
            const auto it = eastl::find_if(drawers.begin(), drawers.end(), [type, name](const Drawer& drawer) { return drawer.type == type && StringView(drawer.name) == name; });
            return it != drawers.end() ? &*it : nullptr;
        }

    }  // namespace

    void Detail::AddFieldDrawer(FieldTypeId type, StringView name, ErasedFieldDrawer drawer) {
        if (Drawer* const existing = FindExact(Registered(), type, name)) {
            existing->draw = eastl::move(drawer);
            return;
        }
        Registered().push_back(Drawer{type, String(name), eastl::move(drawer)});
    }

    void Detail::RemoveFieldDrawer(FieldTypeId type, StringView name) {
        if (const Drawer* const existing = FindExact(Registered(), type, name)) {
            Registered().erase(existing);
        }
    }

    ErasedFieldDrawer* FindFieldDrawer(FieldTypeId type, StringView name) {
        Drawer* found = name.empty() ? nullptr : FindExact(Registered(), type, name);
        if (found == nullptr) {
            found = FindExact(Registered(), type, {});
        }
        return found != nullptr ? &found->draw : nullptr;
    }

}  // namespace BECore
