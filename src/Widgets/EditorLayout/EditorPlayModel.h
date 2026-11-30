#pragma once

#include <BECore/Time/Time.h>
#include <BECore/Utils/EnumUtils.h>
#include <cstdint>

namespace BECore {

    CORE_ENUM(EditorPlayState, uint8_t, Stopped, Playing, Paused)

    /**
     * @brief What the Play / Pause / Step and speed buttons of the editor's main toolbar show, and which of them can be pressed
     *
     * A copy of the engine, which stays the single truth: PlaySession says whether the game runs (@c Stopped while the scenes are edited), GamePause whether
     * it is paused and Time how fast it runs. The buttons change those (`EditorPlayCommands.h`), never the model. Plain data without an ImGui context, so a
     * test can drive it.
     */
    class EditorPlayModel {
    public:
        /// A pause while editing (the manual clock holds one) is no pause of a game, so the state stays Stopped
        void Sync(bool editing, bool paused, double timeScale);

        [[nodiscard]] EditorPlayState GetState() const {
            return _state;
        }
        [[nodiscard]] double GetTimeScale() const {
            return _timeScale;
        }
        [[nodiscard]] bool CanPause() const {
            return _state != EditorPlayState::Stopped;
        }
        [[nodiscard]] bool CanStep() const {
            return _state == EditorPlayState::Paused;
        }
        [[nodiscard]] bool CanSetSpeed() const {
            return _state != EditorPlayState::Stopped;
        }

    private:
        double _timeScale = Time::kNormalTimeScale;
        EditorPlayState _state = EditorPlayState::Stopped;
    };

}  // namespace BECore
