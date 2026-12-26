#pragma once

#include <BECore/File/Path.h>
#include <Common/ReferenceLines.h>

namespace BECore::Tests {

    /// The file @p name of the data folder of the physics tests
    inline Path PhysicsDataFile(StringView name) {
        return Path(__FILE__).Parent() / "data" / name;
    }

    /// The lines of the reference file @p name of that folder without its comments
    inline String ReadReferenceLines(StringView name) {
        return ReadLinesWithoutComments(PhysicsDataFile(name));
    }

}  // namespace BECore::Tests
