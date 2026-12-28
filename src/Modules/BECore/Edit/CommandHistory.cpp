#include "CommandHistory.h"

#include <EASTL/algorithm.h>

namespace BECore {

    bool IsAgentAuthor(StringView author) {
        return !author.empty() && author != kEditorAuthor && author != "console" && author != "replay";
    }

    StringView CutDescribedText(StringView text, size_t maxBytes, bool& cut) {
        if (text.size() <= maxBytes) {
            return text;
        }
        cut = true;
        size_t end = maxBytes;
        while (end > 0 && (static_cast<uint8_t>(text[end]) & 0xC0U) == 0x80U) {
            --end;
        }
        return text.substr(0, end);
    }

    namespace {

        /// Over every history, so that a serial still names one step after a history was set aside for another and brought back
        uint64_t NextStepSerial() {
            static std::atomic<uint64_t> lastSerial{0};
            return lastSerial.fetch_add(1, std::memory_order_relaxed) + 1;
        }

        bool HasNoChange(const EditStep& step) {
            return eastl::all_of(step.commands.begin(), step.commands.end(), [](const UniquePtr<IEditCommand>& command) { return command->HasNoChange(); });
        }

    }  // namespace

    Optional<EditStep> CommandHistory::Push(EditStep step) {
        // Ahead of everything else: an edit that changed nothing must neither drop the redo tail nor end a gesture
        if (HasNoChange(step)) {
            return step;
        }
        // The saved step stays as it was saved: an edit merged into it would leave no position that is the saved document
        const bool joins = _isTopOpen && !step.mergeTarget.empty() && !IsAtSavedPoint() && !_steps.back().kept && _steps.back().mergeTarget == step.mergeTarget && _steps.back().author == step.author;
        Optional<EditStep> dropped;
        if (joins) {
            dropped = Merge(eastl::move(step));
        } else {
            Append(eastl::move(step));
        }
        ++_version;
        return dropped;
    }

    Optional<EditStep> CommandHistory::Merge(EditStep newer) {
        EditStep& top = _steps.back();
        top.label = eastl::move(newer.label);
        for (UniquePtr<IEditCommand>& command : newer.commands) {
            const bool absorbed = eastl::any_of(top.commands.begin(), top.commands.end(), [&](const UniquePtr<IEditCommand>& older) { return older->Absorb(*command); });
            if (!absorbed) {
                top.commands.push_back(eastl::move(command));
            }
        }
        if (!HasNoChange(top)) {
            return {};
        }
        EditStep dropped = eastl::move(top);
        _steps.pop_back();
        --_position;
        _isTopOpen = false;
        return dropped;
    }

    void CommandHistory::Append(EditStep step) {
        if (CanRedo()) {
            _steps.erase(_steps.begin() + _position, _steps.end());
            if (_savedPosition && *_savedPosition > _position) {
                _savedPosition.reset();
            }
        }
        step.serial = NextStepSerial();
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

    void CommandHistory::SetStepWrite(size_t index, DocumentWrite write) {
        if (index >= _steps.size()) {
            return;
        }
        _steps[index].write = eastl::move(write);
        ++_version;
    }

    void CommandHistory::MarkKept(size_t first, size_t count) {
        bool changed = false;
        for (size_t i = first; i < _steps.size() && i - first < count; ++i) {
            changed = changed || !_steps[i].kept;
            _steps[i].kept = true;
        }
        if (changed) {
            ++_version;
        }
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
