#pragma once

#include <BECore/UI/UIBoxStyle.h>
#include <BECore/UI/UIColor.h>

namespace BECore {

    class UIThemes;

    /// A shadow or a glow with the theme token of its colour, which UIBoxStyle keeps beside the spec
    struct UIPaintShadow {
        UIShadowSpec spec;
        PoolString colorToken;

        [[nodiscard]] bool operator==(const UIPaintShadow&) const = default;
    };

    /**
     * @brief The look a variant overrides: a member that is set replaces the authored one while the variant holds. The authored fields are never written to.
     *
     * In a file the members are flat attributes of a `<set>`, spelled as the element's and its components' own (`textColor` of UITextComponent, `tint` of UIImageComponent); only the set ones are
     * written.
     */
    struct UIPaintOverride {
        Optional<UIColor> color;
        Optional<UIColor> hoverColor;
        Optional<UIColor> pressedColor;
        Optional<UIColor> disabledColor;
        Optional<UIColor> selectedColor;
        Optional<UIColor> gradientColor;
        Optional<UIColor> borderColor;
        Optional<float> borderWidth;
        Optional<UIColor> highlight;
        Optional<UIPaintShadow> shadow;
        Optional<UIPaintShadow> glow;
        Optional<float> opacity;
        Optional<UIColor> textColor;
        Optional<UIColor> tint;

        /// Each set member replaces the one of @p target
        void MergeInto(UIPaintOverride& target) const;

        /// Replaces in @p box what of the box is set here
        void ApplyTo(UIBoxStyle& box) const;

        /// Writes the theme's colours into the members that are tokens
        void ResolveTheme(UIThemes& themes);

        [[nodiscard]] bool IsEmpty() const {
            return *this == UIPaintOverride{};
        }

        void Serialize(ISerializer& s) const;
        void Deserialize(IDeserializer& d);

        [[nodiscard]] bool operator==(const UIPaintOverride&) const = default;
    };

}  // namespace BECore
