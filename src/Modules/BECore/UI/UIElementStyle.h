#pragma once

#include <BECore/Reflection/DataAccessor.h>
#include <BECore/UI/UIAttributeIO.h>
#include <BECore/UI/UIRectSpec.h>

namespace BECore {

    /**
     * @brief Everything a variant can change about an element.
     *
     * In a file the style is not a child element: its properties are attributes of the element itself (`anchor`, `anchorMin`, `anchorMax`, `pivot`, `x`, `y`, `width`,
     * `height`, `minWidth`, `maxWidth`, `minHeight`, `maxHeight`, `aspectRatio`, `aspectMode`, `margin`, `flex`, `region`, `direction`, `spacing`, `padding`, `wrapChildren`, `crossAlign`,
     * `fontSize`, `visible`). Only a value that differs from the default is written. A length is "220" or "90%", `margin` and `padding` are one number or
     * "left,top,right,bottom", `anchorMin`, `anchorMax` and `pivot` are "x,y" (fractions, "10%" reads as 0.1, written as 0.1) and are written only when set.
     *
     * These names share the element's attributes with the fields of every control and component (the text component has its own `wrap`), so a new style attribute must not
     * reuse the name of a control field: `UIControlsTest` round-trips every control with everything set and fails on a clash.
     */
    struct UIElementStyle {
        bool visible = true;
        UIRectSpec rect;
        UIStackSpec stack;      ///< used when the element's layout is Stack
        float fontSize = 0.0f;  ///< in UI units; 0 leaves the element's own size. Elements without text ignore it

        [[nodiscard]] bool operator==(const UIElementStyle&) const = default;

        void Serialize(ISerializer& s) const;
        void Deserialize(IDeserializer& d);
        bool VisitProperties(IPropertyVisitor& v);
    };

    namespace Ser {

        /// A field of edges is one attribute in a file: "8" or "left,top,right,bottom"
        template <>
        struct DataAccessor<UIEdges> {
            static constexpr bool kAttributeText = true;

            static void Save(ISerializer& s, const UIEdges& value, StringView key) {
                UIAttr::WriteEdges(s, key, value);
            }

            static bool Load(IDeserializer& d, UIEdges& value, StringView key) {
                return UIAttr::ReadEdges(d, key, value);
            }
        };

        /// The style is flat in a file: it reads and writes the attributes of the object the serializer is in, so there is no @p key element
        template <>
        struct DataAccessor<UIElementStyle> {
            /// The attributes `UIElementStyle::Serialize` writes
            static constexpr StringView kFlatMembers[] = {"visible",   "anchor",   "anchorMin", "anchorMax",    "pivot",       "x",          "y",      "width", "height",
                                                          "minWidth",  "maxWidth", "minHeight", "maxHeight",    "aspectRatio", "aspectMode", "margin", "flex",  "region",
                                                          "direction", "spacing",  "padding",   "wrapChildren", "crossAlign",  "fontSize"};

            static void Save(ISerializer& s, const UIElementStyle& value, StringView /*key*/) {
                value.Serialize(s);
            }

            static bool Load(IDeserializer& d, UIElementStyle& value, StringView /*key*/) {
                value.Deserialize(d);
                return true;
            }
        };

    }  // namespace Ser

}  // namespace BECore
