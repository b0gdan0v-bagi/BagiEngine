#include "RoomProtocolRead.h"

#include <BECore/Control/ControlParams.h>
#include <Rooms/RoomErrors.h>
#include <Rooms/RoomLimits.h>

namespace BECore::RoomProtocolRead {

    [[nodiscard]] std::unexpected<ControlError> Fail(StringView code, String message) {
        return std::unexpected(MakeControlError(code, std::move(message)));
    }

    [[nodiscard]] std::unexpected<ControlError> BadMessage(String message) {
        return Fail(RoomErrors::kBadMessage, std::move(message));
    }

    /// The checks both parsers share, in their order: the size, no raw NUL byte (its own message), the nesting (a text scan before the tape: the
    /// limits are the protocol's, the tape's own bound is far deeper), valid JSON, an object at the root
    [[nodiscard]] std::expected<JsonView, ControlError> TapeMessage(JsonTape& tape, StringView text, size_t maxBytes, size_t maxDepth) {
        if (text.size() > maxBytes) {
            return Fail(RoomErrors::kMessageTooLarge, Format("a message is at most {} bytes", maxBytes));
        }
        if (text.find('\0') != StringView::npos) {
            return BadMessage("the message must not contain a NUL byte");
        }
        if (IsJsonNestedDeeperThan(text, maxDepth)) {
            return BadMessage(Format("the message nests deeper than {} levels", maxDepth));
        }
        if (!tape.Parse(text)) {
            return BadMessage("the message is not valid JSON");
        }
        const JsonView root(tape, 0);
        if (!root.IsObject()) {
            return BadMessage("the message must be a JSON object");
        }
        return root;
    }

    [[nodiscard]] std::expected<String, ControlError> RequireString(JsonView root, StringView key) {
        auto value = GetParamString(root, key);
        if (!value) {
            return BadMessage(Format("'{}' must be a string", key));
        }
        return std::move(*value);
    }

    /// An integer member in [min, max]
    [[nodiscard]] std::expected<int64_t, ControlError> RequireInt(JsonView root, StringView key, int64_t min, int64_t max) {
        const auto value = GetParamInt(root, key);
        if (!value || *value < min || *value > max) {
            return BadMessage(Format("'{}' must be an integer from {} to {}", key, min, max));
        }
        return *value;
    }

    /// An optional member in milliseconds of a turn: nothing when absent, else an integer from 0 to RoomLimits::kMaxTurnLimit
    [[nodiscard]] std::expected<Optional<std::chrono::milliseconds>, ControlError> ReadTurnMilliseconds(JsonView root, StringView key) {
        if (!FindParam(root, key)) {
            return Optional<std::chrono::milliseconds>();
        }
        const auto value = RequireInt(root, key, 0, std::chrono::milliseconds(RoomLimits::kMaxTurnLimit).count());
        if (!value) {
            return std::unexpected(value.error());
        }
        return Optional<std::chrono::milliseconds>(std::chrono::milliseconds(*value));
    }

}  // namespace BECore::RoomProtocolRead
