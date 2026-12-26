#pragma once

#include <BECore/RefCounted/RefCounted.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <cstdint>

namespace BECore {

    class IRenderer;
    class UIElement;
    class UIListItemScope;
    class UIThemes;
    struct UIContentFit;

    /**
     * @brief One behaviour or look of a UIElement: an image, a text, a click. An element is the set of its components, `UIElement::components`.
     *
     * `<element type="UIElement" name="Play" ...><components><component type="UIInputClicker" action="Play"/></components></element>`. The type is the class name in
     * AbstractFactory<UIComponent>. An element holds **one component of each type** (a second of a type in a file is logged and dropped).
     *
     * A component keeps no pointer to its element: every virtual takes the owner, so there is no cycle and nothing dangles. The owner's order is the box, then the components
     * in list order (DrawSelf), then the children, then what draws over them (DrawOverSubtree); the pointer hooks run in list order after the element's own. All the virtuals have empty defaults, so a
     * component overrides what it uses. The pure rules a component applies (the state looks) are not here: they live next to the element (UIStateLook).
     */
    class UIComponent : public RefCounted {
        BE_CLASS(UIComponent, FACTORY_BASE, ELEMENT = component)
    public:
        UIComponent() = default;
        ~UIComponent() override = default;

        /// Draws in the rect of @p owner, after the owner's own box and before its children, with the view transform of the canvas in effect (canvas units)
        virtual void DrawSelf(IRenderer& renderer, UIElement& owner);

        /// The text a `UITextComponent` of the owner shows instead of its own `text`, null for none; the first component that answers wins (`UIElement::GetTextOverride`). Asked on every
        /// draw and check of that text, so it must not allocate in a steady frame. Not const: a component may bring its text up to the present when asked (`UICounterComponent`)
        [[nodiscard]] virtual const String* GetTextOverride(const UIElement& owner);

        /// The component draws over its owner and the whole subtree of it. Asked when the draw list is made, so an answer that changes needs an `Invalidate()`
        [[nodiscard]] virtual bool DrawsOverSubtree() const;

        /// Draws once the owner and its descendants are drawn, their clip gone and the owner's opacity and transition still in effect. Called only when `DrawsOverSubtree()`
        virtual void DrawOverSubtree(IRenderer& renderer, UIElement& owner);

        /// What the component says about its content in a rect of @p width x @p height canvas units at @p scale output pixels per unit; the validator combines it with the owner's
        [[nodiscard]] virtual UIContentFit CheckContent(const UIElement& owner, float width, float height, float scale) const;

        /// The pointer hooks of the owner (`UIElement::OnPress`, `OnDrag`, `OnClick`), forwarded in list order; @p x and @p y in canvas units
        virtual void OnPress(UIElement& owner, float x, float y);
        virtual void OnDrag(UIElement& owner, float x, float y);
        virtual void OnClick(UIElement& owner);

        /// The pointer is over the owner, @p x and @p y in canvas units: called at every motion there, with a button held or not, so a finger is here before its press. Only for an owner
        /// the hit test finds (`TakesPointer` makes it one)
        virtual void OnPointerOver(UIElement& owner, float x, float y);

        /// The pointer left the owner, or its canvas let go of it: a scroll took the gesture, the screen was hidden, disabled or covered
        virtual void OnPointerOut(UIElement& owner);

        /// The wheel turned with the pointer over the owner, at (@p x, @p y) in canvas units, @p dx and @p dy as SDL gives them. Asked before the scroll views
        /// @return true when the component used the turn, so no view moves
        virtual bool OnWheel(UIElement& owner, float x, float y, float dx, float dy);

        /// The component reads the pointer over its owner, so the owner is hit-testable also when it takes no click
        [[nodiscard]] virtual bool TakesPointer() const;

        /// The component keeps each pointer that goes down on its owner, so several pointers hold several such owners of one canvas at once: such a press is no press, hover, scroll or click
        /// of the canvas. Only for an owner the hit test finds
        [[nodiscard]] virtual bool HoldsPointer() const;

        /// The pointer @p which holds the owner: called at its press and at each of its motions, wherever it is, (@p x, @p y) in canvas units. A pointer on an owner that is held, locked or
        /// disabled holds nothing
        virtual void OnHold(UIElement& owner, uint32_t which, float x, float y);

        /// The hold of @p which is over, called once however it ended. It only lets go of what OnHold() fed: the canvas may be in the middle of a draw or of its destructor
        virtual void OnHoldEnd(UIElement& owner, uint32_t which);

        /// The component uses a drag of this direction that begins on its owner, so a scroll view around it leaves such a gesture to it. @p horizontal: the direction the pointer went first
        [[nodiscard]] virtual bool ClaimsDrag(const UIElement& owner, bool horizontal) const;

        /// The owner shows another item of a list now (`UIElement::Recycle`): a component forgets what it keeps about the one before, such as a blend, a gesture or an edit. Called while the list
        /// scrolls, so it allocates nothing
        virtual void OnRecycled(UIElement& owner);

        /// The owner is an element of a list's item: writes the fields that hold an item token (`UIListItemScope`), from the same fields of @p from, the component of the list's template. Called
        /// at every bind of the item, so while the list scrolls
        virtual void BindItemTokens(const UIComponent& from, const UIListItemScope& scope);

        /// Writes the current theme's colours into the colour fields of this component that are tokens (`UIColor::token`); called by `UIElement::ApplyTheme` when the theme version moved.
        /// A component with no colour keeps the empty default
        virtual void ApplyTheme(UIThemes& themes);

        /// The component takes clicks, so the owner is `UIElement::IsInteractive()`: hit-testable, and the validator checks its touch size
        [[nodiscard]] virtual bool MakesInteractive() const;

        /// The component shows the pointer state (hover, press, disabled, selected) in the owner's own box, which then draws with the state look. A panel that only blocks input says
        /// no: it is hovered too and must not light up
        [[nodiscard]] virtual bool GivesStateLook() const;

        /// The component says its owner is *on* (a toggle's variable holds its on value): `UIElement::GetVisualState` puts it in `UIStateLook::State::checked` of an element that owns its state,
        /// and the children of that element are drawn with it (the switch of a toggle row). Nothing else reads it
        [[nodiscard]] virtual bool IsChecked(const UIElement& owner) const;
    };

}  // namespace BECore
