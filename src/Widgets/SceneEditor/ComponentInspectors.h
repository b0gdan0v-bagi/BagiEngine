#pragma once

#include <BECore/Scene/IComponent.h>
#include <BECore/Utils/MoveOnlyFunction.h>

namespace BECore {

    class ComponentBaseline;
    struct ComponentTouches;
    class FieldTooltips;
    struct ReferenceHost;

    /**
     * @brief Inspector function type: renders ImGui widgets for a component
     *
     * Called with the raw IComponent pointer; returns true if any field changed.
     */
    using InspectorFunc = MoveOnlyFunction<bool(IComponent*)>;

    /**
     * @brief Register a custom inspector for a component type (by type hash)
     *
     * @p ownedFields are the serialized names of the fields @p func draws, in static storage: the generic inspector draws every other reflected field
     * under it. With none, @p func stands for the whole component.
     */
    void RegisterComponentInspector(uint64_t typeHash, InspectorFunc func, Span<const StringView> ownedFields = {});

    /**
     * @brief Register a typed custom inspector for component type T
     *
     * Wraps the type-safe callback and registers it under T::GetStaticTypeMeta().typeHash. The wrapper holds a function that is
     * bigger than the default buffer, so it takes one allocation, once per registration at start-up.
     */
    template <typename T>
    void RegisterComponentInspector(MoveOnlyFunction<bool(T&)> func, Span<const StringView> ownedFields = {}) {
        RegisterComponentInspector(T::GetStaticTypeMeta().typeHash, [f = std::move(func)](IComponent* comp) -> bool { return f(static_cast<T&>(*comp)); }, ownedFields);
    }

    /**
     * @brief Render ImGui controls for editing a component's fields
     *
     * Dispatch order:
     *   1. Custom inspector registered via RegisterComponentInspector(), if any, then the generic visitor over the fields it does not own, when it has a list
     *   2. The numbers of InspectorNumbersOf() (a rect, a transform), drawn as the generic inspector draws the fields they stand for and written
     *      through the component's setters. A transform shown in three dimensions stays so until no item is held
     *   3. Generic ImGuiPropertyVisitor via component->AcceptPropertyVisitor()
     *
     * Changes are applied directly to the component (live editing).
     *
     * @param component The component to inspect and edit (must not be null)
     * @param touches Marks the fields a client of the control API changed, and an edit removes the mark; a custom inspector gets a line per mark of its fields at its top, where an edit removes
     * all of those (every mark for one with no list). Null draws the component unmarked
     * @param baseline The defaults or the node file (ComponentBaseline): a field that differs is marked and has a reset arrow, for a custom inspector in a line per field at its top. A click
     * resets once the inspector has run and removes the field's touch mark. Null marks no difference
     * @param tooltips The help of the fields, which a top-level field shows in place of the attribute's tooltip and a custom inspector gets through ShowFieldHelp; null draws no more than the
     * attributes say
     * @param references The node of the component and how a picked node is named, for the picker of a node or component reference; null, for a component that stands in no scene, shows its text
     * @return True if any field was changed, by a reset too
     */
    bool RenderComponentInspector(IComponent* component, const ComponentTouches* touches = nullptr, ComponentBaseline* baseline = nullptr, FieldTooltips* tooltips = nullptr,
                                  const ReferenceHost* references = nullptr);

    /**
     * @brief For a custom inspector: shows the help of the field of this serialized name while the item drawn last is hovered
     *
     * The field is one of the component RenderComponentInspector is drawing. Does nothing outside that call and when it got no tooltips.
     */
    void ShowFieldHelp(StringView field);

}  // namespace BECore
