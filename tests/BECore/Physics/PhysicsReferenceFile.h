#pragma once

#include <BECore/File/Path.h>
#include <Common/TestFiles.h>

namespace BECore::Tests {

    /// The file @p name of the data folder of the physics tests
    inline Path PhysicsDataFile(StringView name) {
        return Path(__FILE__).Parent() / "data" / name;
    }

    /// The lines of the reference file @p name of that folder without its comments
    inline String ReadReferenceLines(StringView name) {
        const String text = ReadFile(PhysicsDataFile(name));
        String lines;
        StringView rest = text;
        while (!rest.empty()) {
            const size_t end = rest.find('\n');
            const StringView line = rest.substr(0, end);
            rest.remove_prefix(end == StringView::npos ? rest.size() : end + 1);
            if (!line.empty() && line.front() != '#') {
                lines.append(line.data(), line.size());
                lines.push_back('\n');
            }
        }
        return lines;
    }

}  // namespace BECore::Tests
