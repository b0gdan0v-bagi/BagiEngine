#pragma once

#include <BECore/Edit/CommandHistory.h>
#include <BECore/RefCounted/New.h>
#include <Widgets/EditorLayout/EditorUndo.h>

namespace BECore::Tests {

    /// A document that is not the scene, for `EditorUndoRegistry::Focus`: it has a step to take back once `AddStep` ran
    class UndoTargetProbe final : public IUndoTarget {
    public:
        [[nodiscard]] const CommandHistory& GetHistory() const override {
            return history;
        }
        [[nodiscard]] bool TakesSteps() const override {
            return takesSteps;
        }
        EditResult JumpTo(size_t /*position*/) override {
            return EditResult::NothingToDo;
        }
        [[nodiscard]] StringView GetDocumentName() const override {
            return "Probe";
        }

        void AddStep() {
            class AnyEditCommand final : public IEditCommand {};
            EditStep step{"Edit", {}, {}};
            step.commands.push_back(MakeUnique<AnyEditCommand>());
            history.Push(eastl::move(step));
        }

        CommandHistory history;
        bool takesSteps = true;
    };

}  // namespace BECore::Tests
