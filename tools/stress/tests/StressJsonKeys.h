#pragma once

#include <BECore/Types/Types.h>
#include <regex>

namespace BECore::Stress::Tests {

    /// The keys of a one-level JSON line in the order they are written, which a parsed document does not keep
    inline Vector<String> KeysInOrder(const String& line) {
        Vector<String> keys;
        const std::regex key("\"([A-Za-z0-9]+)\":");
        for (auto it = std::cregex_iterator(line.data(), line.data() + line.size(), key); it != std::cregex_iterator(); ++it) {
            keys.emplace_back((*it)[1].first, (*it)[1].second);
        }
        return keys;
    }

}  // namespace BECore::Stress::Tests
