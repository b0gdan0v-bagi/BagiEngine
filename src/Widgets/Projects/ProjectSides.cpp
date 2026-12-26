#include "ProjectSides.h"

namespace BECore {

    bool IsNewerBuild(const ProjectBuildRecord& record, const BagiCiBuild& latest) {
        // ISO 8601 of one server and one zone sorts as text
        return latest.id != record.build && latest.madeAt > record.madeAt;
    }

}  // namespace BECore
