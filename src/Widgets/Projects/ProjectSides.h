#pragma once

#include <BECore/FileSystem/SentProject.h>
#include <BECore/Utils/EnumUtils.h>
#include <Widgets/Projects/Builds/BagiCi.h>

/// How a project folder of this computer stands against the sent projects
namespace BECore {

    /// Whether the files of a folder are still those of the build its record names
    CORE_ENUM(ProjectEdits, uint8_t,
              Unknown,  ///< not looked at, or the files could not be told
              Unchanged, Edited)

    CORE_ENUM(ProjectSide, uint8_t,
              Unknown,        ///< treated as the person's own work: never written over
              Same,           ///< nothing changed here, nothing newer is known in the builds
              NewerInBuilds,  ///< unchanged here, so the newer build replaces nothing of the person's
              EditedHere, BothChanged)

    /// Whether @p latest, the build of the record's project that was sent last, replaced the one @p record names. A latest build that is
    /// older than that one (the newer one was deleted) is not newer
    [[nodiscard]] bool IsNewerBuild(const ProjectBuildRecord& record, const BagiCiBuild& latest);

    /// Where a folder stands: @p record is its own, @p latest the build of the record's project that was sent last, nothing when the
    /// builds name none or were not read
    [[nodiscard]] ProjectSide CompareProjectSides(const Optional<ProjectBuildRecord>& record, ProjectEdits edits, const BagiCiBuild* latest);

}  // namespace BECore
