#include "TutorialProgress.h"

#include <EASTL/algorithm.h>
#include <Generated/TutorialProgress.gen.hpp>

namespace BECore {

    bool TutorialRecord::HasSeen(StringView stepId) const {
        return eastl::any_of(seen.begin(), seen.end(), [stepId](const String& entry) { return entry == stepId; });
    }

    const TutorialRecord* TutorialProgress::Find(StringView tutorialId) const {
        for (const TutorialRecord& record : _records) {
            if (record.tutorial == tutorialId) {
                return &record;
            }
        }
        return nullptr;
    }

    bool TutorialProgress::Forget(StringView tutorialId) {
        // Every record of the id: a damaged save may hold two, and the second must not come back as the answer
        const auto kept = eastl::remove_if(_records.begin(), _records.end(), [tutorialId](const TutorialRecord& record) { return record.tutorial == tutorialId; });
        if (kept == _records.end()) {
            return false;
        }
        _records.erase(kept, _records.end());
        ++_version;
        return true;
    }

    void TutorialProgress::Clear() {
        if (!_records.empty()) {
            _records.clear();
            ++_version;
        }
    }

    void TutorialProgress::SetStep(PassKey<TutorialRunner>, StringView tutorialId, StringView stepId) {
        MoveTo(Require(tutorialId), TutorialRecordState::InProgress, stepId);
    }

    void TutorialProgress::MarkSeen(PassKey<TutorialRunner>, StringView tutorialId, StringView stepId) {
        TutorialRecord& record = Require(tutorialId);
        MoveTo(record, TutorialRecordState::InProgress, stepId);
        if (!record.HasSeen(stepId)) {
            record.seen.emplace_back(stepId);
            ++_version;
        }
    }

    void TutorialProgress::Finish(PassKey<TutorialRunner>, StringView tutorialId, TutorialRecordState state) {
        MoveTo(Require(tutorialId), state, {});
    }

    TutorialRecord& TutorialProgress::Require(StringView tutorialId) {
        for (TutorialRecord& record : _records) {
            if (record.tutorial == tutorialId) {
                return record;
            }
        }
        TutorialRecord& added = _records.emplace_back();
        added.tutorial = String(tutorialId);
        ++_version;
        return added;
    }

    void TutorialProgress::MoveTo(TutorialRecord& record, TutorialRecordState state, StringView stepId) {
        if (record.state == state && record.step == stepId) {
            return;
        }
        record.state = state;
        record.step = String(stepId);
        ++_version;
    }

}  // namespace BECore
