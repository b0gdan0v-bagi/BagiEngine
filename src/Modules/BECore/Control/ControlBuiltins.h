#pragma once

#include <BECore/Control/ControlTypes.h>
#include <BECore/Control/JsonView.h>
#include <BECore/Control/JsonWriter.h>
#include <BECore/Types/Types.h>
#include <cstddef>
#include <cstdint>
#include <expected>

namespace BECore {

    class ControlService;

    /// Most frames one `step` may ask for. `quit` still works while a step runs, so a long one can be ended
    inline constexpr uint32_t kMaxStepFrames = 36000;

    /// Most calls one `batch` may hold
    inline constexpr size_t kMaxBatchCalls = 1000;

    /// The frame count at @p key of @p params, 1 to kMaxStepFrames, @p fallback when absent; invalid_params when it is not an integer in range. Client data
    [[nodiscard]] std::expected<uint32_t, ControlError> ReadControlFrames(JsonView params, StringView key, uint32_t fallback);

    /// The seconds per frame at `dt` of @p params, 0 to Time::kMaxFrameTime, kDefaultStepSeconds when absent; invalid_params when out of range. Client data
    [[nodiscard]] std::expected<double, ControlError> ReadControlFrameSeconds(JsonView params);

    /**
     * @brief Registers the methods that need nothing but the core services.
     *
     * Each method's params and summary are its `DescribeMethod` call, which `list_methods` answers; the shapes of the results are in `ControlBuiltinAnswers.h`, except `log_since`, written by hand
     * in `ControlBuiltins.cpp`: `.claude/rules/control-qa-api.md`.
     *
     * `status`, `log_mark` and `log_since` flush the log first, so a line logged earlier in the same frame is counted. This call also starts `ControlService::Log()`.
     *
     * `batch` ends at the first error unless `continueOnError`; `batch` and `quit` are refused per call, and a call that waits for frames (`step`) makes the whole batch wait.
     *
     * The codes of their own: `no_client` (`client_hello` for a call that has no client) and `manual_clock` (`resume` with the manual clock, which only `step` advances). `pause` with the
     * manual clock is a no-op that answers ok. `quit` bypasses the barrier. What `step` means on the real and the manual clock: Control/CLAUDE.md, "Manual clock and `step`".
     *
     * It also registers the by-name, explain, window, bindings and board methods.
     *
     * Registering twice replaces the handlers, so calling this again is harmless.
     */
    void RegisterControlBuiltins(ControlService& service);

}  // namespace BECore
