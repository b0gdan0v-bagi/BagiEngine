#pragma once

#include <BECore/Types/Types.h>

namespace BECore {

    /// What a run of scenarios asks of the program around the control API
    class IScenarioHost {
    public:
        virtual ~IScenarioHost() = default;

        /// The game time the frame that just ended advanced, in seconds; 0 for a held one
        [[nodiscard]] virtual double GetFrameSeconds() const = 0;

        /// The time of the frame that just ended, when it was a frame of the game and not a held one
        [[nodiscard]] virtual Optional<double> GetLastGameFrameMs() const = 0;

        /// Where runs put their pictures, outside any project; empty when there is no such folder
        [[nodiscard]] virtual String GetPictureFolder() const = 0;

        /// Whether the editor runs: scenarios are played from its edited scenes
        [[nodiscard]] virtual bool IsEditorRunMode() const = 0;

        /// Whether a Play runs: the scenes are not the edited ones
        [[nodiscard]] virtual bool IsPlayRunning() const = 0;

        /// Empties the values of `bagi.store` that an agent's Play reads and writes; the person's are not touched
        virtual void ClearTestValues() = 0;

        /// The name of the active scene; empty when there is none
        [[nodiscard]] virtual String GetOpenScene() const = 0;

        /// Makes the loaded scene @p name the active one; false when there is none of that name
        [[nodiscard]] virtual bool OpenScene(StringView name) = 0;
    };

}  // namespace BECore
