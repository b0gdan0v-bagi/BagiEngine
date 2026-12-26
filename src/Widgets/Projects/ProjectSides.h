#pragma once

#include <BECore/FileSystem/SentProject.h>
#include <Widgets/Projects/Builds/BagiCi.h>

/// How a project folder of this computer stands against the sent projects
namespace BECore {

    /// Whether @p latest, the build of the record's project that was sent last, replaced the one @p record names. A latest build that is
    /// older than that one (the newer one was deleted) is not newer
    [[nodiscard]] bool IsNewerBuild(const ProjectBuildRecord& record, const BagiCiBuild& latest);

}  // namespace BECore
