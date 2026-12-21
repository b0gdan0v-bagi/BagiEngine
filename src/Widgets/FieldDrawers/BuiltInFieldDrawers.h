#pragma once

#include <BECore/Reflection/FieldTypeId.h>
#include <BECore/Types/Types.h>
#include <Widgets/FieldDrawers/FieldDrawers.h>
#include <utility>

namespace BECore {

    /// The drawers of one origin. The editor's own and the registered ones are two lists, so a registered drawer wins whichever was added first
    class FieldDrawerList {
    public:
        /// Adds a drawer, or replaces the one of the same type and name (empty: the drawer of the type)
        void Set(FieldTypeId type, StringView name, ErasedFieldDrawer drawer);
        void Remove(FieldTypeId type, StringView name);
        /// The drawer of exactly this type and name; null when there is none
        [[nodiscard]] ErasedFieldDrawer* Find(FieldTypeId type, StringView name);

        template <typename T>
        void SetForType(FieldDrawerFunc<T> func) {
            Set(FieldTypeId::Of<T>(), {}, Detail::EraseFieldDrawer<T>(std::move(func)));
        }

        template <typename T>
        void SetForName(StringView name, FieldDrawerFunc<T> func) {
            Set(FieldTypeId::Of<T>(), name, Detail::EraseFieldDrawer<T>(std::move(func)));
        }

    private:
        struct Drawer {
            FieldTypeId type;
            String name;
            ErasedFieldDrawer draw;
        };

        [[nodiscard]] Drawer* FindDrawer(FieldTypeId type, StringView name);

        Vector<Drawer> _drawers;
    };

    // The editor's own drawers, a function per file. They are called rather than registered from static initializers, which the linker drops
    // from a static library together with a file nothing else refers to

    /// `Color` and `UIColor`
    void AddColorFieldDrawers(FieldDrawerList& drawers);
    /// `Vec2`, `Vec3`, `Rect` and the double `Vec2d`, `Vec3d`; `Vec4`, `Quat`, `Vec4d`, `Quatd` and `Mat4d` take the generic editor
    void AddVectorFieldDrawers(FieldDrawerList& drawers);
    /// `UIAnchor`
    void AddAnchorFieldDrawers(FieldDrawerList& drawers);
    /// A `PoolString` marked `drawer(sprite)`
    void AddSpriteFieldDrawers(FieldDrawerList& drawers);
    /// A `PoolString` or a `String` marked `drawer(node)`
    void AddNodeFieldDrawers(FieldDrawerList& drawers);

}  // namespace BECore
