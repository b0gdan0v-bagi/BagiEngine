#pragma once

#include <BECore/Memory/SlotSeqlock.h>
#include <BECore/Types/Types.h>
#include <cstdint>
#include <utility>

namespace BECore {

    /// The index of a handle that holds no slot
    inline constexpr uint32_t kNoStatsSlot = UINT32_MAX;

    /**
     * @brief The move-only base of a handle of one slot of a StatsRegistry. A default-constructed or moved-from handle is "none".
     *
     * @tparam THandle the derived handle: its Release() gives the slot back before a move assignment takes another
     */
    template <typename THandle>
    class StatsSlotHandle {
    public:
        // One handle per claim: a copy would be a second writer of the slot, and could write or release it after another owner took it
        StatsSlotHandle(const StatsSlotHandle&) = delete;
        StatsSlotHandle& operator=(const StatsSlotHandle&) = delete;

        constexpr StatsSlotHandle(StatsSlotHandle&& other) noexcept : _index(std::exchange(other._index, kNoStatsSlot)) {}

        /// Releases the slot held before
        StatsSlotHandle& operator=(StatsSlotHandle&& other) noexcept {
            if (this != &other) {
                static_cast<THandle&>(*this).Release();
                _index = std::exchange(other._index, kNoStatsSlot);
            }
            return *this;
        }

        [[nodiscard]] constexpr bool IsValid() const {
            return _index != kNoStatsSlot;
        }

    protected:
        constexpr StatsSlotHandle() = default;
        explicit constexpr StatsSlotHandle(uint32_t index) : _index(index) {}
        ~StatsSlotHandle() = default;

        /// Gives the slot back to @p registry, the table it was claimed from; the handle becomes "none"
        template <typename TRegistry>
        void ReleaseFrom(TRegistry& registry) {
            if (_index != kNoStatsSlot) {
                registry.Release(std::exchange(_index, kNoStatsSlot));
            }
        }

        uint32_t _index = kNoStatsSlot;
    };

    /**
     * @brief A fixed table of counter slots that owners claim without a lock or an allocation and readers copy (Memory/CLAUDE.md, "The registry").
     *
     * @tparam TSlot the atomics of one owner: a `SlotSeqlock seqlock` member and `void Load(TEntry&) const`, which reads the fields relaxed
     * @tparam TEntry the plain copy a reader gets
     */
    template <typename TSlot, typename TEntry, uint32_t kMaxSlots>
    class StatsRegistry {
    public:
        /// Takes a free slot and lets @p reset store every field before readers see it; kNoStatsSlot when the table is full
        template <typename TReset>
        [[nodiscard]] uint32_t Claim(TReset&& reset) {
            for (uint32_t index = 0; index < kMaxSlots; ++index) {
                TSlot& slot = _slots[index];
                if (slot.seqlock.TryClaim()) {
                    reset(slot);
                    slot.seqlock.Publish();
                    return index;
                }
            }
            return kNoStatsSlot;
        }

        /// The owner of the slot only
        void Release(uint32_t index) {
            _slots[index].seqlock.Release();
        }

        [[nodiscard]] TSlot& operator[](uint32_t index) {
            return _slots[index];
        }

        [[nodiscard]] uint32_t GetLiveCount() const {
            uint32_t live = 0;
            for (const TSlot& slot : _slots) {
                if (slot.seqlock.IsLive()) {
                    ++live;
                }
            }
            return live;
        }

        /// Calls @p visit with the copy of every live slot that kept one owner during the copy
        template <typename TVisit>
        void ForEach(TVisit&& visit) const {
            for (const TSlot& slot : _slots) {
                TEntry entry;
                if (slot.seqlock.TryRead([&slot, &entry] { slot.Load(entry); })) {
                    visit(entry);
                }
            }
        }

        /// ForEach into @p out, which keeps its capacity
        void CopyInto(Vector<TEntry>& out) const {
            out.clear();
            ForEach([&out](const TEntry& entry) { out.push_back(entry); });
        }

    private:
        TSlot _slots[kMaxSlots];
    };

}  // namespace BECore
