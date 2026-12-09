#include "EditJournal.h"

#include <BECore/Math/NumberUtils.h>

namespace BECore {

    EditKey EditKey::OfComponent(uint64_t node, StringView type, uint32_t ordinal) {
        EditKey key;
        key.kind = EditKeyKind::Component;
        key.node = node;
        key.componentType = type;
        key.componentOrdinal = ordinal;
        return key;
    }

    EditKey EditKey::OfElementList(uint64_t node, StringView type, uint32_t ordinal) {
        EditKey key = OfComponent(node, type, ordinal);
        key.kind = EditKeyKind::ElementList;
        return key;
    }

    EditKey EditKey::OfChildAdded(uint64_t parent, uint64_t child) {
        EditKey key;
        key.kind = EditKeyKind::ChildAdded;
        key.node = parent;
        key.child = child;
        return key;
    }

    EditKey EditKey::OfChildRemoved(uint64_t parent, PoolString name) {
        EditKey key;
        key.kind = EditKeyKind::ChildRemoved;
        key.node = parent;
        key.name = name;
        return key;
    }

    bool EditKey::operator==(const EditKey& other) const {
        return kind == other.kind && node == other.node && child == other.child && name == other.name && componentOrdinal == other.componentOrdinal && componentType == other.componentType &&
               part == other.part && field == other.field && elements == other.elements;
    }

    size_t EditKeyHash::operator()(const EditKey& key) const {
        size_t seed = static_cast<size_t>(StringUtils::GetHash(key.field));
        HashCombine(seed, key.node);
        HashCombine(seed, static_cast<uint8_t>(key.kind));
        HashCombine(seed, key.child);
        HashCombine(seed, key.name.HashValue());
        HashCombine(seed, key.componentOrdinal);
        HashCombine(seed, StringUtils::GetHash(key.componentType));
        HashCombine(seed, StringUtils::GetHash(key.part));
        for (const PoolString name : key.elements) {
            HashCombine(seed, name.HashValue());
        }
        return seed;
    }

    bool EditJournalCommand::Absorb(IEditCommand& newer) {
        auto* const other = dynamic_cast<EditJournalCommand*>(&newer);
        if (other == nullptr) {
            return false;
        }
        _added.insert(_added.end(), eastl::make_move_iterator(other->_added.begin()), eastl::make_move_iterator(other->_added.end()));
        _forgotten.insert(_forgotten.end(), eastl::make_move_iterator(other->_forgotten.begin()), eastl::make_move_iterator(other->_forgotten.end()));
        return true;
    }

    void EditJournalCommand::Apply(EditJournal& journal, EditSide side) const {
        for (const EditKey& key : _added) {
            if (side == EditSide::Before) {
                journal.Forget(key);
            } else {
                journal.Add(key);
            }
        }
        if (side == EditSide::After) {
            for (const EditKey& key : _forgotten) {
                journal.Forget(key);
            }
        }
    }

}  // namespace BECore
