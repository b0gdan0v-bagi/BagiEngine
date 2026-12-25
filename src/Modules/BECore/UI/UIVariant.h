#pragma once

#include <BECore/UI/UIElement.h>
#include <BECore/UI/UIVariantCondition.h>

namespace BECore {

    /// The properties of an element that a variant can override, named as in a file (`visible`, `anchorMin`, ...) with the first letter in capitals
    CORE_ENUM(UIOverrideProperty, uint8_t, Visible, Anchor, AnchorMin, AnchorMax, Pivot, X, Y, Width, Height, Margin, Region, Direction, FontSize, Color, HoverColor, PressedColor, DisabledColor,
              SelectedColor, GradientColor, BorderColor, BorderWidth, Highlight, Shadow, Glow, Opacity, TextColor, Tint)

    /// A set of UIOverrideProperty, a bit per property (`1 << property`)
    using UIOverrideMask = uint32_t;

    [[nodiscard]] constexpr UIOverrideMask OverrideBit(UIOverrideProperty property) {
        return UIOverrideMask{1} << static_cast<uint32_t>(property);
    }

    /// The properties of one named element that a variant replaces; an unset one is left as it is
    struct UIElementOverride {
        PoolString element;
        Optional<bool> visible;
        Optional<UIAnchor> anchor;
        Optional<Vec2> anchorMin;
        Optional<Vec2> anchorMax;
        Optional<Vec2> pivot;
        Optional<UILength> x;
        Optional<UILength> y;
        Optional<UILength> width;
        Optional<UILength> height;
        Optional<UIEdges> margin;     ///< stretched axes only (UIRectSpec::margin)
        Optional<PoolString> region;  ///< an empty name clears the region of the element
        Optional<UIStackDirection> direction;
        Optional<float> fontSize;
        UIPaintOverride paint;  ///< the look, flat among the attributes above in a file

        /// The style part alone
        void ApplyTo(UIElementStyle& style) const;

        /// Writes what is set over `active` and `activePaint` of @p element
        void ApplyTo(UIElement& element) const;

        /// The properties this override sets, the same ones ApplyTo(UIElement&) writes
        [[nodiscard]] UIOverrideMask Properties() const;

        /// In a file: `<set element="Hud" anchor="Top" x="0" width="90%"/>`, only the set properties are attributes
        void Serialize(ISerializer& s) const;
        void Deserialize(IDeserializer& d);

        [[nodiscard]] bool operator==(const UIElementOverride&) const = default;
    };

    /// A responsive variant: while `when` holds for the canvas bounds, `overrides` are in effect
    struct UIVariant {
        UIVariantCondition when;
        Vector<UIElementOverride> overrides;

        /// In a file: `<variant when="orientation:portrait"><overrides><set element="Hud" .../></overrides></variant>`
        void Serialize(ISerializer& s) const;
        void Deserialize(IDeserializer& d);

        [[nodiscard]] bool operator==(const UIVariant&) const = default;
    };

    namespace Ser {

        /// A list of variants is `<variants><variant .../>...</variants>` in a file, not the `item` elements a general vector gets
        template <>
        struct DataAccessor<Vector<UIVariant>> {
            static void Save(ISerializer& s, const Vector<UIVariant>& variants, StringView key);
            static bool Load(IDeserializer& d, Vector<UIVariant>& variants, StringView key);
        };

    }  // namespace Ser

    namespace PropVisit {

        /// The inspector does not edit variants: they are shown as nothing, and a visitor can only change how many there are (VisitSealedList)
        bool Visit(IPropertyVisitor& v, Vector<UIVariant>& variants, StringView key);

    }  // namespace PropVisit

    /// An element and those above it, on the stack of a walk: what a `state:` part is looked for in
    struct UIStateLineage {
        const UIElement& element;
        const UIStateLineage* parent = nullptr;
    };

    /// A named state that is on for an element itself; the element is only compared, never read
    struct UIStateOn {
        const UIElement* element = nullptr;
        PoolString state;

        [[nodiscard]] bool operator==(const UIStateOn&) const = default;
    };

    /// One variant that overrides an element, as UIVariants::Sources() finds it
    struct UIVariantSource {
        size_t index = 0;               ///< the place of the variant in the list, from 0
        UIOverrideMask properties = 0;  ///< what the variant sets on the element (all its overrides that name it, together)

        [[nodiscard]] bool operator==(const UIVariantSource&) const = default;
    };

    class UIVariants {
    public:
        /**
         * @brief Puts into `active` of every element of the tree under @p root the authored `style` with the matching variants applied, and into `activePaint` the look they override.
         *
         * Variants apply in the order of the list, so a later one wins where two set the same property, like CSS. An override names an element;
         * one that names none is ignored. Always starts from `style`, so a shape that no variant matches any more comes back. A variant with states
         * overrides only an element that has each of them on, itself or through an ancestor.
         * @return how many variants matched: the bounds, and for one with states some element its overrides name
         */
        static size_t Apply(UIElement& root, Span<const UIVariant> variants, const Rect& bounds);

        /**
         * @brief What the items of a list need of @p variants: each item then takes its look and its shape from them, by its own states.
         *
         * @p out gets the variants that hold for @p bounds and name an element of @p itemTemplate, in the order of the list, with those overrides only and with the states that are on
         * for @p view (the list and what is above it) taken off their conditions. Empty when no state is left to ask an item for: the items then copy the template as Apply() left it.
         */
        static void CollectForItems(const UIElement& itemTemplate, const UIStateLineage& view, Span<const UIVariant> variants, const Rect& bounds, Vector<UIVariant>& out);

        /**
         * @brief Puts into `active` and `activePaint` of @p item, the copy of @p authored in an item of a list, what Apply() would with the states of this item.
         *
         * @p variants are those of CollectForItems(). @p lineage is @p item and what is above it up to the item itself, each with the element of the template it copies, so a state on
         * either holds.
         */
        static void ApplyToItem(const UIElement& authored, const UIStateLineage& lineage, Span<const UIVariant> variants, UIElement& item);

        /// Appends what of @p states is on in the subtree of @p element, through `children` as Apply() walks it. Allocates only to grow @p found
        static void CollectStatesOn(const UIElement& element, Span<const PoolString> states, Vector<UIStateOn>& found);

        /**
         * @brief The variants that Apply() would let override the element named @p element, in the order of the list, with the properties each sets. Empty: the style is authored.
         *
         * A variant counts when its `when` holds for @p bounds (UIVariantCondition::Matches, the test Apply() uses) and one of its overrides names @p element. A variant with states also needs
         * each of them on for one of @p path, the element asked about and its ancestors (UIElement::FindPathTo); with no path it never counts. The others read no tree, so they are the same for
         * every element of that name, as Apply() is. @p sources is cleared first and keeps its capacity.
         */
        static void Sources(Span<const UIVariant> variants, const Rect& bounds, PoolString element, Vector<UIVariantSource>& sources, Span<const IntrusivePtr<UIElement>> path = {});

        /// The one-line text of Sources() for a tooltip: `authored`, or `variant 2: width, anchor` per variant (the index of the list, from 0; properties in the files' spelling), joined by `; `.
        /// @p text is cleared first and keeps its capacity.
        static void DescribeSources(Span<const UIVariantSource> sources, String& text);
    };

}  // namespace BECore
