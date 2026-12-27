#include "ProjectSides.h"

namespace BECore {

    bool IsNewerBuild(const ProjectBuildRecord& record, const BagiCiBuild& latest) {
        // ISO 8601 of one server and one zone sorts as text
        return latest.id != record.build && latest.madeAt > record.madeAt;
    }

    ProjectSide CompareProjectSides(const Optional<ProjectBuildRecord>& record, ProjectEdits edits, const BagiCiBuild* latest) {
        if (!record || edits == ProjectEdits::Unknown) {
            return ProjectSide::Unknown;
        }
        const bool newer = latest != nullptr && IsNewerBuild(*record, *latest);
        if (edits == ProjectEdits::Edited) {
            return newer ? ProjectSide::BothChanged : ProjectSide::EditedHere;
        }
        return newer ? ProjectSide::NewerInBuilds : ProjectSide::Same;
    }

}  // namespace BECore
