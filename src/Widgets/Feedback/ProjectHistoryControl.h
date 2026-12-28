#pragma once

#include <BECore/Memory/ArenaAllocator.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Reflection/TextView.h>
#include <BECore/Types/Types.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    class ControlService;
    class ProjectHistorySession;

    /// The points `project_history` lists without a `limit`, the most it takes, and the most paths of each list of an answer
    inline constexpr int64_t kDefaultHistoryPoints = 30;
    inline constexpr int64_t kMaxHistoryPoints = 200;
    inline constexpr size_t kMaxHistoryPaths = 200;

    // The answers of `project_history` and `project_restore`. Their texts are views into the locals of the handler while the answer is written

    struct ProjectPointRowAnswer {
        BE_CLASS(ProjectPointRowAnswer)

        BE_REFLECT_FIELD uint64_t added = 0;
        BE_REFLECT_FIELD uint64_t ageSeconds = 0;
        /// Absent for changes no client made
        BE_REFLECT_FIELD Optional<TextView> author;
        BE_REFLECT_FIELD uint64_t changed = 0;
        BE_REFLECT_FIELD TextView label;
        BE_REFLECT_FIELD uint64_t point = 0;
        BE_REFLECT_FIELD uint64_t removed = 0;
        /// Unix time
        BE_REFLECT_FIELD int64_t timeMs = 0;
    };

    /// `project_history` without `point`
    struct ProjectHistoryAnswer {
        BE_CLASS(ProjectHistoryAnswer)

        /// What the last capture could not read; a folder covers what is below it
        BE_REFLECT_FIELD Optional<ArenaVector<TextView>> leftOut;
        /// Newest first
        BE_REFLECT_FIELD ArenaVector<ProjectPointRowAnswer> points;
        /// Why the last capture made no point, or what its point lacks (ProjectHistorySession::GetCaptureProblem())
        BE_REFLECT_FIELD Optional<TextView> problem;
        BE_REFLECT_FIELD uint64_t total = 0;
        BE_REFLECT_FIELD Optional<bool> truncated;
    };

    /// `project_history` of one point
    struct ProjectPointAnswer {
        BE_CLASS(ProjectPointAnswer)

        BE_REFLECT_FIELD ArenaVector<TextView> added;
        BE_REFLECT_FIELD uint64_t ageSeconds = 0;
        BE_REFLECT_FIELD Optional<TextView> author;
        BE_REFLECT_FIELD ArenaVector<TextView> changed;
        BE_REFLECT_FIELD TextView label;
        /// What the point does not hold because it could not be read
        BE_REFLECT_FIELD Optional<ArenaVector<TextView>> leftOut;
        /// The files of the point too large to be copied, which a restore leaves as they are
        BE_REFLECT_FIELD Optional<ArenaVector<TextView>> notKept;
        BE_REFLECT_FIELD uint64_t point = 0;
        BE_REFLECT_FIELD ArenaVector<TextView> removed;
        BE_REFLECT_FIELD int64_t timeMs = 0;
        /// Present (true) when a list was cut
        BE_REFLECT_FIELD Optional<bool> truncated;
    };

    /// `project_restore`
    struct ProjectRestoreAnswer {
        BE_CLASS(ProjectRestoreAnswer)

        /// The point that holds the files as they were, to come back to
        BE_REFLECT_FIELD uint64_t before = 0;
        /// Differ from the point and were not touched
        BE_REFLECT_FIELD ArenaVector<TextView> left;
        BE_REFLECT_FIELD uint64_t point = 0;
        BE_REFLECT_FIELD ArenaVector<TextView> removed;
        BE_REFLECT_FIELD Optional<bool> truncated;
        BE_REFLECT_FIELD ArenaVector<TextView> written;
    };

    /**
     * @brief Registers `project_history` and `project_restore` over @p session on @p service (`.claude/rules/control-editor-api.md`)
     *
     * Both outlive the registration, which `UnregisterProjectHistoryControl` ends.
     */
    void RegisterProjectHistoryControl(ControlService& service, ProjectHistorySession& session);

    void UnregisterProjectHistoryControl(ControlService& service);

}  // namespace BECore
