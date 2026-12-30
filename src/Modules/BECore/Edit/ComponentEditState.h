#pragma once

#include <BECore/Edit/ComponentEdit.h>
#include <BECore/Edit/ReflectedEditState.h>
#include <BECore/RefCounted/IntrusivePtr.h>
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
     * Capture before something may write the component, Diff after it. The fields and the cost of a capture are those of `ReflectedEditState`. A canvas
     * is captured element by element (every one under its root, with its UI components) in place of its `elements` field.
     */
    class ComponentEditState {
    public:
        void Capture(IComponent& component);

        /// What changed since the last `Capture`, which must have been of @p component
        [[nodiscard]] ComponentEdit Diff(IComponent& component) const;

        /// `UIElement::name` that the element at @p path had at the last `Capture`, which Diff compares with; empty for a path with no element
        [[nodiscard]] PoolString FindElementName(const UIElementPath& path) const;

        /// Whether the last `Capture` took @p element of the canvas, or its UI component of the class @p part
        [[nodiscard]] bool Holds(const UIElement& element, StringView part) const;

        /// Holds() and it was at @p path then: Diff() says nothing of an object that a list edit took elsewhere, which is no sign that it did not change
        [[nodiscard]] bool HoldsAt(const UIElement& element, const UIElementPath& path, StringView part) const;

        /// Lets go of the captured component and of what its canvas holds, for a state kept between uses: the next call is a `Capture`, which still finds the texts
        void Release();

        /// The fields that hold the tree of a canvas, whose elements and UI components are compared one by one
        [[nodiscard]] static bool IsTreeField(const FieldRef& field);

    private:
        /// The component itself, an element of its canvas or a UI component of one
        struct Object {
            /// Both held, so that no new object takes the address of a removed one between Capture and Diff; null for the component itself
            IntrusivePtr<UIElement> element;
            IntrusivePtr<UIComponent> part;
            UIElementPath path;
            PoolString name;
            UIRectSpec rect;
            /// Empty for a type that is not registered
            ReflectedEditState state;

            /// Whether this is @p other, or its UI component of the class @p partType
            [[nodiscard]] bool Is(const UIElement& other, StringView partType) const;
        };

        void CaptureObject(UIElement* element, UIComponent* part, const TypedRef& object);
        void CaptureChildren(UIElement& parent);

        /// Only to tell that Diff asks about the same one
        const IComponent* _component = nullptr;
        /// In the order of a walk of the tree: an element, its UI components, its children
        Vector<Object> _objects;
        size_t _objectCount = 0;
        /// The path of the walk of a capture
        UIElementPath _path;
        ReflectedFieldLayouts _layouts{&ComponentEditState::IsTreeField};
    };

}  // namespace BECore
