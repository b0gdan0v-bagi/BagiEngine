#pragma once

#include <atomic>
#include <cstdint>

namespace BECore {

    /**
     * @brief Who owns one slot of a statistics table, and how a reader copies it without a lock (Memory/CLAUDE.md, "The registry").
     *
     * The slot's fields belong to the caller and are atomics, accessed relaxed: written by the owner, the first time between TryClaim and Publish, and read
     * inside the `copy` of TryRead. Publish and Release are the owner's calls only.
     */
    class SlotSeqlock {
    public:
        struct NoPause {
            void operator()() const {}
        };

        /// Takes a free slot; readers skip it until Publish, so the caller fills every field in between
        [[nodiscard]] bool TryClaim() {
            uint32_t expected = Free;
            // Pairs with the previous owner's Release: its field stores come before the new owner's
            if (!_state.compare_exchange_strong(expected, Claiming, std::memory_order_acq_rel)) {
                return false;
            }
            // Release: a reader that takes this epoch sees at least Claiming, never the previous owner's Live
            _epoch.fetch_add(1, std::memory_order_release);
            // A release on the bump does not hold the later field stores below it. This fence does, and pairs with the fence of TryRead
            std::atomic_thread_fence(std::memory_order_release);
            return true;
        }

        void Publish() {
            _state.store(Live, std::memory_order_release);
        }

        void Release() {
            // Before Free: a reader that takes this epoch and still sees Live copies the leaving owner's fields, which are whole, and the next claim bumps again
            _epoch.fetch_add(1, std::memory_order_release);
            _state.store(Free, std::memory_order_release);
        }

        [[nodiscard]] bool IsLive() const {
            return _state.load(std::memory_order_acquire) == Live;
        }

        /**
         * @brief Calls @p copy when the slot is live.
         * @param betweenChecks runs between the two loads that precede the copy: the seam of a test, empty otherwise
         * @return true when what @p copy read belongs to one owner; on false it is to be dropped
         */
        template <typename TCopy, typename TPause = NoPause>
        [[nodiscard]] bool TryRead(TCopy&& copy, TPause&& betweenChecks = {}) const {
            // The epoch first: a claim bumps it after taking the slot, so a reader with the new epoch cannot see the previous owner's Live. The other order
            // takes the old Live, then the new epoch, and accepts fields half written by the next owner
            const uint32_t epoch = _epoch.load(std::memory_order_acquire);
            betweenChecks();
            if (!IsLive()) {
                return false;
            }
            copy();
            std::atomic_thread_fence(std::memory_order_acquire);
            return _epoch.load(std::memory_order_relaxed) == epoch && _state.load(std::memory_order_relaxed) == Live;
        }

    private:
        enum State : uint32_t {
            Free,
            Claiming,
            Live,
        };

        std::atomic<uint32_t> _state{Free};
        // Bumped on every claim and release, so a reader sees a slot that changed hands during its copy
        std::atomic<uint32_t> _epoch{0};
    };

}  // namespace BECore
