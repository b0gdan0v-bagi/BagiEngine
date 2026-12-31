#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Reflection/PropertyAccess.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Types/Types.h>
#include <expected>

namespace BECore {

    class SceneNode;
    struct SheetRow;

    struct ScenesRestoredEvent;

    template <typename T>
    class Task;

    namespace SheetEvents {
        struct SheetChangedEvent;
    }  // namespace SheetEvents

    /// One value of a sheet written into one field of a component on the node
    struct SheetLink {
        BE_CLASS(SheetLink)

        /// `<Sheet>.<name>`
        BE_REFLECT_FIELD String value;
        /// The type name of the component
        BE_REFLECT_FIELD PoolString component;
        /// The path of the field as the control API takes it: `x`, `values.torquePerForce`
        BE_REFLECT_FIELD String field;
    };

    /**
     * @brief Writes values of the project's calculation sheets into fields of the components of its node (`Values/Sheet/CLAUDE.md`, "A scene reads a sheet")
     *
     * It writes by a main-thread task, so while the scenes are edited too: after it is attached or woken, after a sheet or its own list changes and after the Stop
     * of a Play, never in a steady frame. A write is the reflected write of a client, told to the component, and no step of the edit history.
     */
    class SheetLinkComponent : public IComponent {
        BE_CLASS(SheetLinkComponent, ICON = ruler, CATEGORY = logic)
    public:
        BE_REFLECT_FIELD Vector<SheetLink> _links;
        /// The links that wrote nothing and why; empty when all of them did. Never saved
        BE_REFLECT_FIELD BE_FIELD_ATTRS(readonly) String _warning;

        bool HasOnDraw() const override {
            return false;
        }

        void OnAttached() override;
        void OnPropertyWritten(StringView field) override;
        void ReportProblems(const SceneNode& node, ComponentProblems& problems) const override;
        void OnEnabledChanged() override;

        [[nodiscard]] bool WantsInspectorWrites() const override {
            return true;
        }

        [[nodiscard]] bool IsFieldSaved(StringView field) const override {
            return field != "warning";
        }

    private:
        /// What a link writes and where
        struct Target {
            IComponent* component = nullptr;
            PropertyValue current;
            PropertyValue value;
        };

        /// What @p link writes on @p node, or why it can write nothing
        [[nodiscard]] static std::expected<Target, String> Resolve(const SceneNode& node, const SheetLink& link);

        void OnSheetChanged(const SheetEvents::SheetChangedEvent& event);
        void OnScenesRestored(const ScenesRestoredEvent& event);
        /// Has the links written once by a task, however often it is asked before that
        void Ask();
        static Task<void> ApplyLater(IntrusivePtr<SheetLinkComponent> self);
        void Apply();

        bool _pending = false;
    };

}  // namespace BECore
