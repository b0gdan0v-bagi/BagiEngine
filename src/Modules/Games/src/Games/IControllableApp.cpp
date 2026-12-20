#include "IControllableApp.h"

namespace BECore {

    std::expected<void, ControlError> IControllableApp::SetState(JsonView) {
        return std::unexpected(MakeControlError(GameControlErrors::kUnsupported, "this game cannot load a state"));
    }

    bool IControllableApp::IsReplayable() const {
        return false;
    }

    std::expected<void, ControlError> IControllableApp::WriteReplayStart(JsonWriter& writer) const {
        writer.BeginObject();
        writer.EndObject();
        return {};
    }

}  // namespace BECore
