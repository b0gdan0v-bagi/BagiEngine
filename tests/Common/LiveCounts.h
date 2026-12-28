#pragma once

#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/RefCounted/RefCounted.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <cstddef>
#include <cstdint>
#include <utility>

namespace BECore::Tests {

    CORE_ENUM(LiveKind, uint8_t, ColorTarget, RenderTarget, Texture, Buffer, DepthTexture)

    inline constexpr size_t kLiveKindCount = EnumUtils<LiveKind>::Count();

    /// What a recording renderer or device has made and not destroyed yet. Its objects hold it, so it outlives its maker while one of them does.
    class LiveCounts : public RefCountedAtomic {
    public:
        struct Totals {
            uint64_t count = 0;
            uint64_t bytes = 0;

            bool operator==(const Totals&) const = default;
        };

        [[nodiscard]] const Totals& Of(LiveKind kind) const {
            return _totals[static_cast<size_t>(kind)];
        }

    private:
        friend class LiveEntry;

        Array<Totals, kLiveKindCount> _totals{};
    };

    /// A member of a recorded object: counted from its construction to its destruction. Without counts it counts nothing.
    class LiveEntry {
    public:
        LiveEntry(IntrusivePtr<LiveCounts> counts, LiveKind kind, uint64_t bytes) : _counts(std::move(counts)), _kind(kind), _bytes(bytes) {
            if (_counts) {
                LiveCounts::Totals& totals = _counts->_totals[static_cast<size_t>(_kind)];
                ++totals.count;
                totals.bytes += _bytes;
            }
        }

        LiveEntry(const LiveEntry&) = delete;
        LiveEntry& operator=(const LiveEntry&) = delete;

        ~LiveEntry() {
            if (_counts) {
                LiveCounts::Totals& totals = _counts->_totals[static_cast<size_t>(_kind)];
                --totals.count;
                totals.bytes -= _bytes;
            }
        }

    private:
        IntrusivePtr<LiveCounts> _counts;
        LiveKind _kind = LiveKind::Texture;
        uint64_t _bytes = 0;
    };

}  // namespace BECore::Tests
