#pragma once

#include <Games/IControllableGame.h>

namespace BECore::Demo {

    class DemoGame;

    /**
     * @brief The external control API of BagiDemo: which scene shows, and a way to show another.
     *
     * State: {"scene", "scenes": [..]}, the names of the active scene and of every loaded one.
     *
     * Actions: {"scene", "type": "switch_scene"}, listed for each scene that does not show. PerformAction also accepts the one that shows and then
     * changes nothing; its outcome is {"scene"}. A missing field or an unknown scene is invalid_params, illegal_action is only for an unknown `type`.
     *
     * Reset takes no options: it shows the scene the game starts on and reloads none.
     */
    class DemoGameControl : public IControllableGame {
    public:
        explicit DemoGameControl(DemoGame& game) : _game(game) {}

        [[nodiscard]] std::expected<void, ControlError> WriteState(JsonWriter& writer) const override;
        [[nodiscard]] std::expected<void, ControlError> WriteActions(JsonWriter& writer) const override;
        std::expected<void, ControlError> PerformAction(JsonView action, JsonWriter& outcome) override;
        std::expected<void, ControlError> Reset(JsonView options) override;
        [[nodiscard]] uint64_t GetStateVersion() const override {
            return _version;
        }

        /// The game says that what the state shows may be new: it started, or another scene shows
        void NoteChange() {
            ++_version;
        }

    private:
        DemoGame& _game;
        uint64_t _version = 0;
    };

}  // namespace BECore::Demo
