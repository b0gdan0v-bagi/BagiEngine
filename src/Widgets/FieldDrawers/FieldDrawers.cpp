#include "FieldDrawers.h"

#include <EASTL/algorithm.h>
#include <Widgets/FieldDrawers/BuiltInFieldDrawers.h>

namespace BECore {

    namespace {

        // A function-local static: registrations come from static initializers of other files
        FieldDrawerList& Registered() {
            static FieldDrawerList drawers;
            return drawers;
        }

        FieldDrawerList& BuiltIn() {
            static FieldDrawerList drawers = [] {
                FieldDrawerList list;
                AddColorFieldDrawers(list);
                AddVectorFieldDrawers(list);
                AddAnchorFieldDrawers(list);
                AddSpriteFieldDrawers(list);
                AddNodeFieldDrawers(list);
                return list;
            }();
            return drawers;
        }

        ErasedFieldDrawer* FindInBoth(FieldTypeId type, StringView name) {
            ErasedFieldDrawer* const registered = Registered().Find(type, name);
            return registered != nullptr ? registered : BuiltIn().Find(type, name);
        }

    }  // namespace

    void FieldDrawerList::Set(FieldTypeId type, StringView name, ErasedFieldDrawer drawer) {
        if (Drawer* const existing = FindDrawer(type, name)) {
            existing->draw = eastl::move(drawer);
            return;
        }
        _drawers.push_back(Drawer{type, String(name), eastl::move(drawer)});
    }

    void FieldDrawerList::Remove(FieldTypeId type, StringView name) {
        if (const Drawer* const existing = FindDrawer(type, name)) {
            _drawers.erase(existing);
        }
    }

    ErasedFieldDrawer* FieldDrawerList::Find(FieldTypeId type, StringView name) {
        Drawer* const drawer = FindDrawer(type, name);
        return drawer != nullptr ? &drawer->draw : nullptr;
    }

    FieldDrawerList::Drawer* FieldDrawerList::FindDrawer(FieldTypeId type, StringView name) {
        const auto it = eastl::find_if(_drawers.begin(), _drawers.end(), [type, name](const Drawer& drawer) { return drawer.type == type && StringView(drawer.name) == name; });
        return it != _drawers.end() ? &*it : nullptr;
    }

    void Detail::AddFieldDrawer(FieldTypeId type, StringView name, ErasedFieldDrawer drawer) {
        Registered().Set(type, name, eastl::move(drawer));
    }

    void Detail::RemoveFieldDrawer(FieldTypeId type, StringView name) {
        Registered().Remove(type, name);
    }

    ErasedFieldDrawer* FindFieldDrawer(FieldTypeId type, StringView name) {
        if (!name.empty()) {
            if (ErasedFieldDrawer* const named = FindInBoth(type, name)) {
                return named;
            }
        }
        return FindInBoth(type, {});
    }

}  // namespace BECore
