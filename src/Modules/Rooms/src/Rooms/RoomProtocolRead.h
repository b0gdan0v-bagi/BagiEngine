#pragma once

#include <BECore/Control/ControlTypes.h>
#include <BECore/Control/JsonTape.h>
#include <BECore/Control/JsonView.h>
#include <chrono>

// Shared by the two protocol readers and no API of the module: what each check refuses and says is part of the protocol, so both sides read with the same code.
namespace BECore::RoomProtocolRead {

    [[nodiscard]] std::unexpected<ControlError> Fail(StringView code, String message);
    [[nodiscard]] std::unexpected<ControlError> BadMessage(String message);
    [[nodiscard]] std::expected<JsonView, ControlError> TapeMessage(JsonTape& tape, StringView text, size_t maxBytes, size_t maxDepth);
    [[nodiscard]] std::expected<String, ControlError> RequireString(JsonView root, StringView key);
    [[nodiscard]] std::expected<int64_t, ControlError> RequireInt(JsonView root, StringView key, int64_t min, int64_t max);
    [[nodiscard]] std::expected<Optional<std::chrono::milliseconds>, ControlError> ReadTurnMilliseconds(JsonView root, StringView key);

}  // namespace BECore::RoomProtocolRead
