#include "EditJournal.h"

#include <BECore/Math/NumberUtils.h>

namespace BECore {

    bool EditKey::operator==(const EditKey& other) const {
        return node == other.node && componentOrdinal == other.componentOrdinal && componentType == other.componentType && part == other.part && field == other.field && elements == other.elements;
    }

    size_t EditKeyHash::operator()(const EditKey& key) const {
        size_t seed = static_cast<size_t>(StringUtils::GetHash(key.field));
        HashCombine(seed, key.node);
        HashCombine(seed, key.componentOrdinal);
        HashCombine(seed, StringUtils::GetHash(key.componentType));
        HashCombine(seed, StringUtils::GetHash(key.part));
        for (const PoolString name : key.elements) {
            HashCombine(seed, name.HashValue());
        }
        return seed;
    }

}  // namespace BECore
