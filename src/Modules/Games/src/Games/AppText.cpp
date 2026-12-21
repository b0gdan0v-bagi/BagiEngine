#include "AppText.h"

#include <BECore/Control/JsonTape.h>
#include <BECore/Control/JsonView.h>
#include <BECore/Control/JsonWriter.h>
#include <Games/IControllableApp.h>

namespace BECore {

    namespace {

        using WriteFn = FunctionRef<std::expected<void, ControlError>(JsonWriter&)>;

        std::expected<String, ControlError> WriteText(WriteFn write) {
            String text;
            JsonWriter writer(text);
            if (auto written = write(writer); !written) {
                return std::unexpected(std::move(written.error()));
            }
            if (!writer.IsComplete()) {
                return std::unexpected(MakeControlError(ControlErrors::kInternalError, "the app wrote no complete value"));
            }
            return text;
        }

        /// Tapes @p json and calls @p call with its root
        template <typename TCall>
        auto WithView(StringView json, TCall&& call) -> decltype(call(JsonView())) {
            JsonTape tape;
            if (const auto parsed = tape.Parse(json); !parsed) {
                return std::unexpected(MakeControlError(ControlErrors::kInvalidParams, Format("not JSON: {}", parsed.error().message)));
            }
            return call(JsonView(tape, 0));
        }

    }  // namespace

    std::expected<String, ControlError> StateText(const IControllableApp& app) {
        return WriteText([&](JsonWriter& writer) { return app.WriteState(writer); });
    }

    std::expected<String, ControlError> ActionsText(const IControllableApp& app) {
        return WriteText([&](JsonWriter& writer) { return app.WriteActions(writer); });
    }

    std::expected<String, ControlError> ReplayStartText(const IControllableApp& app) {
        return WriteText([&](JsonWriter& writer) { return app.WriteReplayStart(writer); });
    }

    std::expected<String, ControlError> PerformActionText(IControllableApp& app, StringView actionJson) {
        return WithView(actionJson, [&](JsonView action) { return WriteText([&](JsonWriter& writer) { return app.PerformAction(action, writer); }); });
    }

    std::expected<void, ControlError> ResetText(IControllableApp& app, StringView optionsJson) {
        return WithView(optionsJson, [&](JsonView options) { return app.Reset(options); });
    }

    std::expected<void, ControlError> SetStateText(IControllableApp& app, StringView stateJson) {
        return WithView(stateJson, [&](JsonView state) { return app.SetState(state); });
    }

}  // namespace BECore
