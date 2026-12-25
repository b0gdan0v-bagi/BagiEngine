#include "UIVariant.h"

#include <BECore/Reflection/IDeserializer.h>
#include <BECore/Reflection/ISerializer.h>
#include <BECore/Reflection/PropertyVisitorDispatch.h>
#include <BECore/UI/UIAttributeIO.h>
#include <BECore/Utils/AsciiText.h>

namespace BECore {

    namespace {

        constexpr StringView kOverridesKey = "overrides";
        constexpr StringView kOverrideItem = "set";
        constexpr StringView kVariantItem = "variant";

        template <typename T>
        void SaveItems(ISerializer& s, const Vector<T>& items, StringView key, StringView itemName) {
            size_t count = items.size();
            if (s.BeginArray(key, itemName, count)) {
                for (const T& item : items) {
                    if (s.BeginArrayElement()) {
                        item.Serialize(s);
                        s.EndArrayElement();
                    }
                }
                s.EndArray();
            }
        }

        template <typename T>
        bool LoadItems(IDeserializer& d, Vector<T>& items, StringView key, StringView itemName) {
            size_t count = 0;
            if (!d.BeginArray(key, itemName, count)) {
                return false;
            }
            items.clear();
            for (size_t i = 0; i < count; ++i) {
                if (d.BeginArrayElement()) {
                    T item;
                    item.Deserialize(d);
                    items.push_back(eastl::move(item));
                    d.EndArrayElement();
                }
            }
            d.EndArray();
            return true;
        }

        void ResetActive(UIElement& element) {
            element.active = element.style;
            element.activePaint = {};
            for (const auto& child : element.children) {
                ResetActive(*child);
            }
        }

        bool IsOnFor(const UIStateLineage& lineage, PoolString state) {
            for (const UIStateLineage* at = &lineage; at; at = at->parent) {
                if (at->element.IsStateOn(state)) {
                    return true;
                }
            }
            return false;
        }

        bool AreAllOn(const UIStateLineage& lineage, const Vector<PoolString>& states) {
            return std::all_of(states.begin(), states.end(), [&lineage](PoolString state) { return IsOnFor(lineage, state); });
        }

        bool HasElement(const UIElement& element, PoolString name) {
            return element.name == name || std::any_of(element.children.begin(), element.children.end(), [name](const auto& child) { return HasElement(*child, name); });
        }

        /// Marks the elements a paint of @p override can reach and, when the size condition @p matches, applies it to those the states hold for. @return whether some element took it
        bool ApplyOverride(UIElement& element, const UIElementOverride& override, const Vector<PoolString>& states, bool matches, const UIStateLineage* parent) {
            const UIStateLineage lineage{element, parent};
            bool applied = false;
            if (element.name == override.element) {
                if (!override.paint.IsEmpty()) {
                    element.MarkRepaintable();
                }
                if (matches && AreAllOn(lineage, states)) {
                    override.ApplyTo(element);
                    applied = true;
                }
            }
            for (const auto& child : element.children) {
                applied = ApplyOverride(*child, override, states, matches, &lineage) || applied;
            }
            return applied;
        }

    }  // namespace

    void UIElementOverride::ApplyTo(UIElementStyle& style) const {
        if (visible) {
            style.visible = *visible;
        }
        if (anchor) {
            style.rect.anchor = *anchor;
        }
        if (anchorMin) {
            style.rect.anchorMin = *anchorMin;
        }
        if (anchorMax) {
            style.rect.anchorMax = *anchorMax;
        }
        if (pivot) {
            style.rect.pivot = *pivot;
        }
        if (x) {
            style.rect.x = *x;
        }
        if (y) {
            style.rect.y = *y;
        }
        if (width) {
            style.rect.width = *width;
        }
        if (height) {
            style.rect.height = *height;
        }
        if (margin) {
            style.rect.margin = *margin;
        }
        if (region) {
            style.rect.region = *region;
        }
        if (direction) {
            style.stack.direction = *direction;
        }
        if (fontSize) {
            style.fontSize = *fontSize;
        }
    }

    void UIElementOverride::ApplyTo(UIElement& element) const {
        ApplyTo(element.active);
        if (!paint.IsEmpty()) {
            paint.MergeInto(element.activePaint);
            element.ResetTheme();  // a token among the new values has no channels yet
        }
    }

    UIOverrideMask UIElementOverride::Properties() const {
        UIOverrideMask mask = 0;
        const auto add = [&mask](bool isSet, UIOverrideProperty property) {
            if (isSet) {
                mask |= OverrideBit(property);
            }
        };
        add(visible.has_value(), UIOverrideProperty::Visible);
        add(anchor.has_value(), UIOverrideProperty::Anchor);
        add(anchorMin.has_value(), UIOverrideProperty::AnchorMin);
        add(anchorMax.has_value(), UIOverrideProperty::AnchorMax);
        add(pivot.has_value(), UIOverrideProperty::Pivot);
        add(x.has_value(), UIOverrideProperty::X);
        add(y.has_value(), UIOverrideProperty::Y);
        add(width.has_value(), UIOverrideProperty::Width);
        add(height.has_value(), UIOverrideProperty::Height);
        add(margin.has_value(), UIOverrideProperty::Margin);
        add(region.has_value(), UIOverrideProperty::Region);
        add(direction.has_value(), UIOverrideProperty::Direction);
        add(fontSize.has_value(), UIOverrideProperty::FontSize);
        add(paint.color.has_value(), UIOverrideProperty::Color);
        add(paint.hoverColor.has_value(), UIOverrideProperty::HoverColor);
        add(paint.pressedColor.has_value(), UIOverrideProperty::PressedColor);
        add(paint.disabledColor.has_value(), UIOverrideProperty::DisabledColor);
        add(paint.selectedColor.has_value(), UIOverrideProperty::SelectedColor);
        add(paint.gradientColor.has_value(), UIOverrideProperty::GradientColor);
        add(paint.borderColor.has_value(), UIOverrideProperty::BorderColor);
        add(paint.borderWidth.has_value(), UIOverrideProperty::BorderWidth);
        add(paint.highlight.has_value(), UIOverrideProperty::Highlight);
        add(paint.shadow.has_value(), UIOverrideProperty::Shadow);
        add(paint.glow.has_value(), UIOverrideProperty::Glow);
        add(paint.opacity.has_value(), UIOverrideProperty::Opacity);
        add(paint.textColor.has_value(), UIOverrideProperty::TextColor);
        add(paint.tint.has_value(), UIOverrideProperty::Tint);
        return mask;
    }

    void UIElementOverride::Serialize(ISerializer& s) const {
        Ser::DataAccessor<PoolString>::Save(s, element, "element");
        UIAttr::WriteOptional(s, "visible", visible);
        UIAttr::WriteOptional(s, "anchor", anchor);
        UIAttr::WriteOptionalVec2Fraction(s, "anchorMin", anchorMin);
        UIAttr::WriteOptionalVec2Fraction(s, "anchorMax", anchorMax);
        UIAttr::WriteOptionalVec2Fraction(s, "pivot", pivot);
        if (x) {
            UIAttr::WriteLength(s, "x", *x);
        }
        if (y) {
            UIAttr::WriteLength(s, "y", *y);
        }
        if (width) {
            UIAttr::WriteLength(s, "width", *width);
        }
        if (height) {
            UIAttr::WriteLength(s, "height", *height);
        }
        UIAttr::WriteOptionalEdges(s, "margin", margin);
        UIAttr::WriteOptional(s, "region", region);
        UIAttr::WriteOptional(s, "direction", direction);
        UIAttr::WriteOptional(s, "fontSize", fontSize);
        paint.Serialize(s);
    }

    void UIElementOverride::Deserialize(IDeserializer& d) {
        Ser::Load(d, element, "element");
        UIAttr::ReadOptional(d, "visible", visible);
        UIAttr::ReadOptional(d, "anchor", anchor);
        UIAttr::ReadOptionalVec2Fraction(d, "anchorMin", anchorMin);
        UIAttr::ReadOptionalVec2Fraction(d, "anchorMax", anchorMax);
        UIAttr::ReadOptionalVec2Fraction(d, "pivot", pivot);
        UIAttr::ReadOptionalLength(d, "x", x);
        UIAttr::ReadOptionalLength(d, "y", y);
        UIAttr::ReadOptionalLength(d, "width", width);
        UIAttr::ReadOptionalLength(d, "height", height);
        UIAttr::ReadOptionalEdges(d, "margin", margin);
        UIAttr::ReadOptional(d, "region", region);
        UIAttr::ReadOptional(d, "direction", direction);
        UIAttr::ReadOptional(d, "fontSize", fontSize);
        paint.Deserialize(d);
    }

    void UIVariant::Serialize(ISerializer& s) const {
        const String text = when.ToText();
        s.WriteAttribute("when", StringView(text));
        SaveItems(s, overrides, kOverridesKey, kOverrideItem);
    }

    void UIVariant::Deserialize(IDeserializer& d) {
        String text;
        if (d.ReadAttribute("when", text)) {
            const auto condition = UIVariantCondition::FromText(StringView(text));
            if (condition) {
                when = *condition;
            } else {
                d.ReportError("when", StringView(condition.error().c_str()));
            }
        }
        LoadItems(d, overrides, kOverridesKey, kOverrideItem);
    }

    bool PropVisit::Visit(IPropertyVisitor& v, Vector<UIVariant>& variants, StringView key) {
        const ListInfo info{variants.size(), true, !variants.empty(), false};
        ListRequest request;
        v.VisitSealedList(key, info, request);
        return Detail::ApplyListRequest(variants, info, request);
    }

    void Ser::DataAccessor<Vector<UIVariant>>::Save(ISerializer& s, const Vector<UIVariant>& variants, StringView key) {
        SaveItems(s, variants, key, kVariantItem);
    }

    bool Ser::DataAccessor<Vector<UIVariant>>::Load(IDeserializer& d, Vector<UIVariant>& variants, StringView key) {
        return LoadItems(d, variants, key, kVariantItem);
    }

    size_t UIVariants::Apply(UIElement& root, Span<const UIVariant> variants, const Rect& bounds) {
        ResetActive(root);
        size_t matched = 0;
        for (const UIVariant& variant : variants) {
            const bool matches = variant.when.Matches(bounds);
            bool applied = false;
            for (const UIElementOverride& override : variant.overrides) {
                if (matches || !override.paint.IsEmpty()) {
                    applied = ApplyOverride(root, override, variant.when.states, matches, nullptr) || applied;
                }
            }
            if (matches && (applied || variant.when.states.empty())) {
                ++matched;
            }
        }
        return matched;
    }

    void UIVariants::CollectForItems(const UIElement& itemTemplate, const UIStateLineage& view, Span<const UIVariant> variants, const Rect& bounds, Vector<UIVariant>& out) {
        out.clear();
        if (std::all_of(variants.begin(), variants.end(), [](const UIVariant& variant) { return variant.when.states.empty(); })) {
            return;
        }
        bool asksItem = false;
        for (const UIVariant& variant : variants) {
            if (!variant.when.Matches(bounds)) {
                continue;
            }
            UIVariant taken;
            for (const UIElementOverride& override : variant.overrides) {
                if (HasElement(itemTemplate, override.element)) {
                    taken.overrides.push_back(override);
                }
            }
            if (taken.overrides.empty()) {
                continue;
            }
            for (const PoolString state : variant.when.states) {
                if (!IsOnFor(view, state)) {
                    taken.when.states.push_back(state);
                }
            }
            asksItem = asksItem || !taken.when.states.empty();
            out.push_back(eastl::move(taken));
        }
        if (!asksItem) {
            out.clear();
        }
    }

    void UIVariants::ApplyToItem(const UIElement& authored, const UIStateLineage& lineage, Span<const UIVariant> variants, UIElement& item) {
        item.active = authored.style;
        item.activePaint = {};
        for (const UIVariant& variant : variants) {
            if (!AreAllOn(lineage, variant.when.states)) {
                continue;
            }
            for (const UIElementOverride& override : variant.overrides) {
                if (override.element == authored.name) {
                    override.ApplyTo(item);
                }
            }
        }
    }

    void UIVariants::CollectStatesOn(const UIElement& element, Span<const PoolString> states, Vector<UIStateOn>& found) {
        for (const PoolString state : states) {
            if (element.IsStateOn(state)) {
                found.push_back({&element, state});
            }
        }
        for (const auto& child : element.children) {
            CollectStatesOn(*child, states, found);
        }
    }

    void UIVariants::Sources(Span<const UIVariant> variants, const Rect& bounds, PoolString element, Vector<UIVariantSource>& sources, Span<const IntrusivePtr<UIElement>> path) {
        sources.clear();
        for (size_t index = 0; index < variants.size(); ++index) {
            const UIVariant& variant = variants[index];
            const bool statesOn = std::all_of(variant.when.states.begin(), variant.when.states.end(),
                                              [path](PoolString state) { return std::any_of(path.begin(), path.end(), [state](const auto& step) { return step->IsStateOn(state); }); });
            if (!statesOn || !variant.when.Matches(bounds)) {
                continue;
            }
            UIOverrideMask properties = 0;
            for (const UIElementOverride& override : variant.overrides) {
                if (override.element == element) {
                    properties |= override.Properties();
                }
            }
            if (properties != 0) {
                sources.push_back({index, properties});
            }
        }
    }

    void UIVariants::DescribeSources(Span<const UIVariantSource> sources, String& text) {
        static_assert(EnumUtils<UIOverrideProperty>::Count() <= std::numeric_limits<UIOverrideMask>::digits, "UIOverrideMask has a bit per property");
        text.clear();
        if (sources.empty()) {
            text += "authored";
            return;
        }
        bool firstSource = true;
        for (const UIVariantSource& source : sources) {
            text += firstSource ? "variant " : "; variant ";
            firstSource = false;
            FormatTo(eastl::back_inserter(text), "{}", source.index);
            bool firstProperty = true;
            for (const UIOverrideProperty property : EnumUtils<UIOverrideProperty>::Values()) {
                if ((source.properties & OverrideBit(property)) == 0) {
                    continue;
                }
                text += firstProperty ? ": " : ", ";
                firstProperty = false;
                const StringView name = EnumUtils<UIOverrideProperty>::ToString(property);
                // The files spell a property with a small first letter (anchorMin)
                text += AsciiText::ToLower(name[0]);
                text.append(name.data() + 1, name.size() - 1);
            }
        }
    }

}  // namespace BECore
