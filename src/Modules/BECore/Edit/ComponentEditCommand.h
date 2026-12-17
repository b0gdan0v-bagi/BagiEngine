#pragma once

#include <BECore/Edit/CommandHistory.h>
#include <BECore/Edit/ComponentEdit.h>
#include <BECore/Types/Types.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    class IComponent;

    /// Names a component of a scene without pointing at it
    struct ComponentAddress {
        uint64_t node = 0;  ///< `SceneNode::GetRuntimeId()`
        size_t index = 0;   ///< among the components of the node
        StringView type;    ///< the class name (`ClassMeta`, static storage)

        [[nodiscard]] bool operator==(const ComponentAddress&) const = default;
    };

    /// The change of the fields of one component, as a step of a CommandHistory holds it
    class ComponentEditCommand : public IEditCommand {
    public:
        /// @p edit is what `ComponentEditState::Diff` of the component at @p address answered
        ComponentEditCommand(const ComponentAddress& address, ComponentEdit edit);

        [[nodiscard]] const ComponentAddress& GetAddress() const {
            return _address;
        }

        [[nodiscard]] const ComponentEdit& GetEdit() const {
            return _edit;
        }

        /**
         * @brief Writes one side of every changed field into @p component, which the caller found at `GetAddress()`, in place: no element is made anew
         *
         * All values first, `enabled` last of them and through `SetEnabled`, then `OnPropertyWritten` for each written field of the component, and once for
         * `elements` when anything of an element was written. False when a change found no place (another class, no element of that name at the path, no such
         * UI component or field) or its text was refused; the others are written all the same.
         */
        [[nodiscard]] bool Apply(IComponent& component, EditSide side) const;

        [[nodiscard]] bool Absorb(IEditCommand& newer) override;

        [[nodiscard]] bool HasNoChange() const override {
            return _edit.fields.empty();
        }

        /// The node and class, and each field with its sides; a field of a canvas element has the path of the element in `elements[i].children[j]` form
        void Describe(EditDescription& into) const override;

    private:
        /// The index here of the element @p newer is about, which is added when there is none
        [[nodiscard]] size_t AbsorbElement(const EditedElement& newer);

        ComponentAddress _address;
        ComponentEdit _edit;
    };

}  // namespace BECore
