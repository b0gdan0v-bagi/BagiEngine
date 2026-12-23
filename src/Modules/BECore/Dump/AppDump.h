#pragma once

#include <BECore/Dump/StateDump.h>
#include <BECore/Types/Types.h>
#include <expected>

namespace BECore {

    class PlaySession;
    class SceneManager;

    /// The dump of the running app @p app: the scenes of @p scenes, the clock, the UI variables and windows, and a row for each thing that is not saved
    [[nodiscard]] StateDump CaptureStateDump(StringView app, const SceneManager& scenes);

    /**
     * @brief Loads @p dump over the running app as a restart of the run of @p session; the pause stays as it is
     *
     * An error leaves the live app untouched. Called between the parts of a frame, as PlaySession::Stop().
     *
     * @return a row for each thing of @p dump that did not come back although the dump holds it (a node that could not be made); the rest is loaded
     */
    [[nodiscard]] std::expected<Vector<StateDumpUnsaved>, StateDumpError> LoadStateDump(const StateDump& dump, PlaySession& session);

}  // namespace BECore
