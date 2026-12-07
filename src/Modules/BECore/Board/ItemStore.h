#pragma once

#include <BECore/Assert/AssertMacros.h>
#include <BECore/Types/Types.h>
#include <cstddef>
#include <cstdint>
#include <limits>

namespace BECore {

    /// Names one record of an ItemStore. A default one, and one whose record was removed, name nothing, whatever stands in the slot since
    struct ItemHandle {
        uint32_t slot = 0;
        uint32_t generation = 0;  ///< zero is that of no record

        [[nodiscard]] bool operator==(const ItemHandle&) const = default;
    };

    /**
     * @brief Records in one dense array, to be walked linearly, each also found through its handle with no search
     *
     * A removal moves the last record into the gap, so the position of a record in GetRecords() means nothing: an order that matters is a key in the record.
     * A pointer, a reference or a span into the store holds until the next Add(), Remove() or Clear(). Nothing is allocated while the store stays within a
     * size it had before or reserved.
     */
    template <typename TRecord>
    class ItemStore {
    public:
        ItemHandle Add(TRecord record) {
            uint32_t slotIdx = _firstFree;
            if (slotIdx == kNone) {
                slotIdx = static_cast<uint32_t>(_slots.size());
                _slots.push_back({});
            } else {
                _firstFree = _slots[slotIdx].position;
            }
            _slots[slotIdx].position = static_cast<uint32_t>(_records.size());
            _records.push_back(eastl::move(record));
            _recordSlots.push_back(slotIdx);
            return {slotIdx, _slots[slotIdx].generation};
        }

        /// False when @p handle names nothing. The record dies after the store is whole again, so its destructor may use the store
        bool Remove(ItemHandle handle) {
            if (Find(handle) == nullptr) {
                return false;
            }
            const uint32_t position = _slots[handle.slot].position;
            const TRecord removed = eastl::move(_records[position]);
            const size_t last = _records.size() - 1;
            if (position != last) {
                _records[position] = eastl::move(_records[last]);
                _recordSlots[position] = _recordSlots[last];
                _slots[_recordSlots[position]].position = position;
            }
            _records.pop_back();
            _recordSlots.pop_back();
            Free(handle.slot);
            return true;
        }

        [[nodiscard]] TRecord* Find(ItemHandle handle) {
            return Names(handle) ? &_records[_slots[handle.slot].position] : nullptr;
        }

        [[nodiscard]] const TRecord* Find(ItemHandle handle) const {
            return Names(handle) ? &_records[_slots[handle.slot].position] : nullptr;
        }

        [[nodiscard]] Span<TRecord> GetRecords() {
            return {_records.data(), _records.size()};
        }

        [[nodiscard]] Span<const TRecord> GetRecords() const {
            return {_records.data(), _records.size()};
        }

        /// The handle of the record at @p position of GetRecords()
        [[nodiscard]] ItemHandle GetHandle(size_t position) const {
            ASSERT(position < _records.size());
            const uint32_t slotIdx = _recordSlots[position];
            return {slotIdx, _slots[slotIdx].generation};
        }

        [[nodiscard]] size_t GetSize() const {
            return _records.size();
        }

        [[nodiscard]] bool IsEmpty() const {
            return _records.empty();
        }

        void Reserve(size_t count) {
            _records.reserve(count);
            _recordSlots.reserve(count);
            _slots.reserve(count);
        }

        /// Removes every record; the handles given so far stay stale
        void Clear() {
            while (!_records.empty()) {
                Remove(GetHandle(_records.size() - 1));
            }
        }

    private:
        static constexpr uint32_t kNone = std::numeric_limits<uint32_t>::max();

        struct Slot {
            uint32_t generation = 1;  ///< of the handle that names the slot now, or of the next one while it is free
            uint32_t position = 0;    ///< of the record in _records; in a free slot the next free one
        };

        [[nodiscard]] bool Names(ItemHandle handle) const {
            return handle.slot < _slots.size() && _slots[handle.slot].generation == handle.generation;
        }

        void Free(uint32_t slotIdx) {
            Slot& slot = _slots[slotIdx];
            if (++slot.generation == 0) {
                slot.generation = 1;
            }
            slot.position = _firstFree;
            _firstFree = slotIdx;
        }

        Vector<TRecord> _records;
        Vector<uint32_t> _recordSlots;  // the slot of the record at the same position
        Vector<Slot> _slots;
        uint32_t _firstFree = kNone;
    };

}  // namespace BECore
