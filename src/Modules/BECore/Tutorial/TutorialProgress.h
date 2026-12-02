#pragma once

#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <BECore/Utils/PassKey.h>
#include <cstdint>

namespace BECore {

    class TutorialRunner;

    /// How far a player got with a tutorial. A completed and a skipped one start again only by a replay
    CORE_ENUM(TutorialRecordState, uint8_t, InProgress, Completed, Skipped)

    /// What is known of one tutorial. The ids are `String` and compared as text: a save is untrusted and must not grow the pool of texts
    struct TutorialRecord {
        BE_CLASS(TutorialRecord)

        BE_REFLECT_FIELD String tutorial;
        BE_REFLECT_FIELD TutorialRecordState state = TutorialRecordState::InProgress;
        /// The step an unfinished run resumes at; empty once finished
        BE_REFLECT_FIELD String step;
        /// The ids of the steps that were shown
        BE_REFLECT_FIELD Vector<String> seen;

        [[nodiscard]] bool HasSeen(StringView stepId) const;
    };

    /**
     * @brief What a player has done in the tutorials: a field a game puts into the state of its own save (`Tutorial/CLAUDE.md`)
     *
     * A record of a tutorial or a step the content does not have is kept: a newer build may know it.
     */
    class TutorialProgress {
        BE_CLASS(TutorialProgress)

    public:
        /// Null for a tutorial that never started or was forgotten
        [[nodiscard]] const TutorialRecord* Find(StringView tutorialId) const;

        /// The tutorial starts as new again; false when nothing was known of it
        bool Forget(StringView tutorialId);

        void Clear();

        /// Grows with every change, so a game knows when to save; not saved itself
        [[nodiscard]] uint64_t GetVersion() const {
            return _version;
        }

        /// The tutorial is in progress at this step
        void SetStep(PassKey<TutorialRunner>, StringView tutorialId, StringView stepId);
        /// The tutorial is in progress at this step, and the step was shown
        void MarkSeen(PassKey<TutorialRunner>, StringView tutorialId, StringView stepId);
        /// @p state is `Completed` or `Skipped`
        void Finish(PassKey<TutorialRunner>, StringView tutorialId, TutorialRecordState state);

    private:
        /// The record of the tutorial, added when there is none
        TutorialRecord& Require(StringView tutorialId);
        void MoveTo(TutorialRecord& record, TutorialRecordState state, StringView stepId);

        BE_REFLECT_FIELD Vector<TutorialRecord> _records;
        uint64_t _version = 0;
    };

}  // namespace BECore
