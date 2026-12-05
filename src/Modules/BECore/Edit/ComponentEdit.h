#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/TypeInfo.h>
#include <BECore/Types/Types.h>
#include <BECore/UI/UIRectSpec.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    class UIElement;

    /// The child indices that lead from the root of a canvas (`UICanvasComponent::GetRoot()`) to one of its elements
    using UIElementPath = SmallVector<uint32_t, 8>;

    /// An element of a canvas of which an edit changed a field, its own or one of a UI component of it
    struct EditedElement {
        UIElementPath path;
        /// `UIElement::name` on either side: another name at the path means another element
        PoolString nameBefore;
        PoolString nameAfter;
        /// `style.rect` on either side, for whoever saves the rects into node files
        UIRectSpec rectBefore;
        UIRectSpec rectAfter;
    };

    /// One field that differs, as the XML text its `FieldDesc::save` writes on either side
    struct EditedField {
        /// Index into `ComponentEdit::elements`; empty for a field of the component itself
        Optional<size_t> element;
        /// The class of the UI component of that element which has the field; empty for a field of the element itself
        StringView part;
        /// The field of the reflected type (static storage), found again in the type of the object the text is applied to
        const FieldDesc* field = nullptr;
        String before;
        String after;
    };

    /// What differs between two states of one component
    struct ComponentEdit {
        Vector<EditedElement> elements;
        Vector<EditedField> fields;
        /**
         * @brief An element or a UI component of the canvas was added, removed or moved between the two states, which no field change takes back
         *
         * `fields` holds nothing of an element or a UI component that did not stay where it was.
         */
        bool elementTreeChanged = false;
    };

    /// The element at @p path below @p root; null when there is none
    [[nodiscard]] UIElement* FindElementAt(UIElement& root, const UIElementPath& path);

    /// The way from @p root down to @p searched, appended to @p path; false, with @p path as it was, when it is not below
    [[nodiscard]] bool FindPathOfElement(const UIElement& root, const UIElement& searched, UIElementPath& path);

}  // namespace BECore
