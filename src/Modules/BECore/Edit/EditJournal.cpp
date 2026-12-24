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

    EditKey EditKey::OfChildRemoved(uint64_t parent, PoolString name, uint32_t ordinal) {
        EditKey key;
        key.kind = EditKeyKind::ChildRemoved;
        key.node = parent;
        key.name = name;
        key.componentOrdinal = ordinal;
        return key;
    }

    EditKey EditKey::OfComponentRemoved(uint64_t node, StringView type, PoolString identity, uint32_t ordinal) {
        EditKey key = OfComponent(node, type, ordinal);
        key.kind = EditKeyKind::ComponentRemoved;
        key.name = identity;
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

    void EditJournal::Renumber(uint64_t node, StringView type, FunctionRef<Optional<uint32_t>(uint32_t)> renumber, Vector<EditKey>& taken, Vector<EditKey>& added) {
        Vector<EditKey> old;
        Vector<EditKey> renumbered;
        for (const EditKey& key : _keys) {
            if (key.node != node || key.componentType != type || key.kind == EditKeyKind::ComponentRemoved) {
                continue;
            }
            const Optional<uint32_t> ordinal = renumber(key.componentOrdinal);
            if (ordinal == key.componentOrdinal) {
                continue;
            }
            old.push_back(key);
            if (ordinal) {
                renumbered.push_back(key);
                renumbered.back().componentOrdinal = *ordinal;
            }
        }
        // All out before any goes in: two that swap their places would meet
        for (const EditKey& key : old) {
            _keys.erase(key);
        }
        for (EditKey& key : renumbered) {
            if (_keys.insert(key).second && eastl::find(old.begin(), old.end(), key) == old.end()) {
                added.push_back(eastl::move(key));
            }
        }
        for (EditKey& key : old) {
            if (!Has(key)) {
                taken.push_back(eastl::move(key));
            }
        }
        _version += taken.empty() && added.empty() ? 0u : 1u;
    }

    namespace {

        bool IsRemovalRecord(const EditKey& key) {
            return key.kind == EditKeyKind::ComponentRemoved || key.kind == EditKeyKind::ChildRemoved;
        }

        bool IsRemovalOfSame(const EditKey& key, const EditKey& record) {
            return key.kind == record.kind && key.node == record.node && key.name == record.name && key.componentType == record.componentType;
        }

    }  // namespace

    uint32_t EditJournal::CountRemovals(const EditKey& record) const {
        return static_cast<uint32_t>(eastl::count_if(_keys.begin(), _keys.end(), [&record](const EditKey& key) { return IsRemovalOfSame(key, record); }));
    }

    Optional<EditKey> EditJournal::ForgetRecord(const EditKey& key) {
        if (!IsRemovalRecord(key)) {
            return Forget(key) ? Optional<EditKey>(key) : Optional<EditKey>();
        }
        if (key.componentOrdinal >= CountRemovals(key)) {
            return {};
        }
        EditKey last = key;
        last.componentOrdinal = 0;
        for (const EditKey& held : _keys) {
            if (IsRemovalOfSame(held, key)) {
                last.componentOrdinal = eastl::max(last.componentOrdinal, held.componentOrdinal);
            }
        }
        Forget(last);
        return last;
    }

    uint32_t EditJournal::RemovalOrdinal(uint64_t node, StringView type, PoolString identity, const Vector<EditKey>& pending) const {
        return FirstFree(EditKey::OfComponentRemoved(node, type, identity, 0), pending).componentOrdinal;
    }

    EditKey EditJournal::NextChildRemoval(uint64_t parent, PoolString name) const {
        return FirstFree(EditKey::OfChildRemoved(parent, name), {});
    }

    EditKey EditJournal::FirstFree(EditKey record, const Vector<EditKey>& pending) const {
        while (Has(record) || eastl::find(pending.begin(), pending.end(), record) != pending.end()) {
            ++record.componentOrdinal;
        }
        return record;
    }

    bool EditJournalCommand::Absorb(IEditCommand& newer) {
        auto* const other = dynamic_cast<EditJournalCommand*>(&newer);
        if (other == nullptr || !_taken.empty() || !other->_taken.empty()) {
            return false;
        }
        _added.insert(_added.end(), eastl::make_move_iterator(other->_added.begin()), eastl::make_move_iterator(other->_added.end()));
        _forgotten.insert(_forgotten.end(), eastl::make_move_iterator(other->_forgotten.begin()), eastl::make_move_iterator(other->_forgotten.end()));
        return true;
    }

    void EditJournalCommand::Apply(EditJournal& journal, EditSide side) const {
        const bool forward = side == EditSide::After;
        for (const EditKey& key : forward ? _taken : _added) {
            journal.Forget(key);
        }
        for (const EditKey& key : forward ? _added : _taken) {
            journal.Add(key);
        }
        if (forward) {
            for (const EditKey& key : _forgotten) {
                journal.Forget(key);
            }
        }
    }

}  // namespace BECore
