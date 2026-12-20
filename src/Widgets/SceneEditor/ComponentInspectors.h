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
     * With @p touches the fields a client of the control API changed are marked, and an edit removes the mark: the generic inspector marks each field where
     * it stands, a custom one gets a line per mark of its fields at its top and an edit there removes all of those (every mark for one with no list). With
     * no mark and no flash nothing differs.
     *
     * With @p baseline (the defaults of a ComponentDefaults, or the node file of an instance) the fields that differ from it are marked and have a reset
     * arrow (DrawDefaultMark): the generic inspector beside each field, a custom one in a line per field of its own at its top. A click asks the baseline for the
     * reset once the inspector has run and removes the field's touch mark; the answer is true then. A field that does not differ draws nothing more.
     *
     * With @p tooltips a top-level field of the generic inspector shows its help tooltip in place of the attribute's one, and a custom inspector gets the same
     * tooltips through ShowFieldHelp.
     *
     * With @p references the generic inspector shows a node or component reference with a picker; without it such a field is its text.
     *
     * @param component The component to inspect and edit (must not be null)
     * @param touches What TouchHighlights knows of this component; null draws it unmarked
     * @param baseline What the component is compared with and reset by; null marks no difference
     * @param tooltips The help of the fields; null draws no more than the attributes say
     * @param references The node of the component and how a picked node is named; null for a component that stands in no scene
     * @return True if any field was changed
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
