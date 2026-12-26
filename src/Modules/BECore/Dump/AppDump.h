#pragma once

#include <BECore/Dump/StateDump.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/FunctionRef.h>
#include <expected>

namespace BECore {

    class IDeserializer;
    class ISerializer;
    class PlaySession;
    class SceneManager;

    /**
     * @brief The dump of the running app @p app: the scenes of @p scenes, the clock, the UI variables and windows, the app's own state and a row for
     * each thing that is not saved
     *
     * @p saveApp is IApp::SaveRunState() of the app: this module knows no app. The default is an app without the hook.
     */
    [[nodiscard]] StateDump CaptureStateDump(StringView app, const SceneManager& scenes, FunctionRef<bool(ISerializer&)> saveApp = [](ISerializer&) { return false; });

    /**
     * @brief Loads @p dump over the running app as a restart of the run of @p session; the pause stays as it is
     *
     * An error leaves the live app untouched. Called between the parts of a frame, as PlaySession::Stop(). @p loadApp is IApp::LoadRunState() of
     * the app, called last and only when the dump has the app's state.
     *
     * @return a row for each thing of @p dump that did not come back although the dump holds it (a node that could not be made, the app's state
     * that was not taken); the rest is loaded
     */
    [[nodiscard]] std::expected<Vector<StateDumpUnsaved>, StateDumpError> LoadStateDump(
        const StateDump& dump, PlaySession& session, FunctionRef<bool(IDeserializer&)> loadApp = [](IDeserializer&) { return false; });

}  // namespace BECore
