#pragma once

#include <BECore/Edit/ComponentEdit.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Reflection/TypeRegistry.h>
#include <BECore/Types/Types.h>
#include <BECore/UI/UIComponent.h>
#include <BECore/UI/UIElement.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    class IComponent;

    /**
     * @brief What a component holds at one moment, to tell afterwards what an edit changed
     *
     * Capture before something may write the component, Diff after it. The fields are those that can be saved and loaded, of the component's type and its
     * parents, hidden and readonly ones too. A canvas is captured element by element (every one under its root, with its UI components) in place of its
     * `elements` field. Kept and captured again and again by its user: a capture serializes a field only when the hash of what it saves moved, so capturing
     * an unchanged component again allocates nothing (unless the save of a field itself does, as a hash map's does).
     */
    class ComponentEditState {
    public:
        void Capture(IComponent& component);

        /// What changed since the last `Capture`, which must have been of @p component
        [[nodiscard]] ComponentEdit Diff(IComponent& component) const;

    private:
        struct Field {
            const FieldDesc* desc = nullptr;
            uint64_t hash = 0;
            String text;
        };

        /// The component itself, an element of its canvas or a UI component of one
        struct Object {
            /// Both held, so that no new object takes the address of a removed one between Capture and Diff; null for the component itself
            IntrusivePtr<UIElement> element;
            IntrusivePtr<UIComponent> part;
            UIElementPath path;
            PoolString name;
            UIRectSpec rect;
            /// Of the object's type, in `_layouts`; null for a type that is not registered
            const Vector<FieldRef>* layout = nullptr;
            Vector<Field> fields;
        };

        /// The fields that are captured of a type, found once
        const Vector<FieldRef>& LayoutOf(const TypeInfo& type);
        void CaptureObject(UIElement* element, UIComponent* part, const TypedRef& object);
        void CaptureChildren(UIElement& parent);

        /// Only to tell that Diff asks about the same one
        const IComponent* _component = nullptr;
        /// In the order of a walk of the tree: an element, its UI components, its children
        Vector<Object> _objects;
        size_t _objectCount = 0;
        /// The path of the walk of a capture
        UIElementPath _path;
        HashMap<uint64_t, UniquePtr<Vector<FieldRef>>> _layouts;
    };

}  // namespace BECore
