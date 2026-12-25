#include "CommandHistory.h"

#include <EASTL/algorithm.h>

namespace BECore {

    namespace {

        bool HasNoChange(const EditStep& step) {
            return eastl::all_of(step.commands.begin(), step.commands.end(), [](const UniquePtr<IEditCommand>& command) { return command->HasNoChange(); });
        }

    }  // namespace

    void CommandHistory::Push(EditStep step) {
        // Ahead of everything else: an edit that changed nothing must neither drop the redo tail nor end a gesture
        if (HasNoChange(step)) {
            return;
        }
        // The saved step stays as it was saved: an edit merged into it would leave no position that is the saved document
        if (_isTopOpen && !step.mergeTarget.empty() && _steps.back().mergeTarget == step.mergeTarget && !IsAtSavedPoint()) {
            Merge(eastl::move(step));
        } else {
            Append(eastl::move(step));
        }
        ++_version;
    }

    void CommandHistory::Merge(EditStep newer) {
        EditStep& top = _steps.back();
        top.label = eastl::move(newer.label);
        for (UniquePtr<IEditCommand>& command : newer.commands) {
            const bool absorbed = eastl::any_of(top.commands.begin(), top.commands.end(), [&](const UniquePtr<IEditCommand>& older) { return older->Absorb(*command); });
            if (!absorbed) {
                top.commands.push_back(eastl::move(command));
            }
        }
        if (HasNoChange(top)) {
            _steps.pop_back();
            --_position;
            _isTopOpen = false;
        }
    }

    void CommandHistory::Append(EditStep step) {
        if (CanRedo()) {
            _steps.erase(_steps.begin() + _position, _steps.end());
            if (_savedPosition && *_savedPosition > _position) {
                _savedPosition.reset();
            }
        }
        _steps.push_back(eastl::move(step));
        ++_position;
        _isTopOpen = true;
        if (_steps.size() > kMaxSteps) {
            // Position 0 is the document before the oldest step, which nothing leads back to once that step is gone
            _steps.erase(_steps.begin());
            ++_dropped;
            --_position;
            if (_savedPosition == size_t{0}) {
                _savedPosition.reset();
            } else if (_savedPosition) {
                --*_savedPosition;
            }
        }
    }

    EditResult CommandHistory::Undo(ApplyCommand apply) {
        return CanUndo() ? JumpTo(_position - 1, apply) : EditResult::NothingToDo;
    }

    EditResult CommandHistory::Redo(ApplyCommand apply) {
        return CanRedo() ? JumpTo(_position + 1, apply) : EditResult::NothingToDo;
    }

    EditResult CommandHistory::JumpTo(size_t position, ApplyCommand apply) {
        if (position == _position || position > _steps.size()) {
            return EditResult::NothingToDo;
        }
        _isTopOpen = false;
        EditResult result = EditResult::Applied;
        while (_position > position) {
            --_position;
            if (!ApplyStep(_position, EditSide::Before, apply)) {
                DropStep(_position);
                result = EditResult::StepDropped;
            }
        }
        while (_position < position) {
            if (ApplyStep(_position, EditSide::After, apply)) {
                ++_position;
            } else {
                // The step lies before the wanted position, which therefore moves down with the steps after it
                DropStep(_position);
                --position;
                result = EditResult::StepDropped;
            }
        }
        ++_version;
        return result;
    }

    bool CommandHistory::ApplyStep(size_t index, EditSide side, ApplyCommand apply) {
        Vector<UniquePtr<IEditCommand>>& commands = _steps[index].commands;
        const size_t count = commands.size();
        bool applied = true;
        for (size_t i = 0; i < count; ++i) {
            IEditCommand& command = *commands[side == EditSide::Before ? count - 1 - i : i];
            if (!apply(command, side)) {
                applied = false;
            }
        }
        return applied;
    }

    void CommandHistory::DropStep(size_t index) {
        LOG_WARNING("[CommandHistory] '{}' no longer applies: the step is dropped", _steps[index].label);
        _steps.erase(_steps.begin() + index);
        // The document holds a part of the step, or lacks it, and no position stands for that
        _savedPosition.reset();
    }

    const EditStep& CommandHistory::GetStep(size_t index) const {
        ASSERT(index < _steps.size());
        return _steps[index];
    }

    void CommandHistory::SetStepAuthor(size_t index, String author) {
        if (index >= _steps.size()) {
            return;
        }
        _steps[index].author = eastl::move(author);
        ++_version;
    }

    void CommandHistory::MarkSaved() {
        if (!IsAtSavedPoint()) {
            _savedPosition = _position;
            ++_version;
        }
    }

    void CommandHistory::ForgetSavedPoint() {
        if (_savedPosition) {
            _savedPosition.reset();
            ++_version;
        }
    }

    void CommandHistory::Clear() {
        _isTopOpen = false;
        _dropped = 0;
        if (_steps.empty() && _savedPosition == size_t{0}) {
            return;
        }
        _steps.clear();
        _position = 0;
        _savedPosition = size_t{0};
        ++_version;
    }

}  // namespace BECore
