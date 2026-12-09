#pragma once

#include <Games/IControllableGame.h>

namespace BECore::Demo {

    class DemoGame;

    /**
     * @brief The external control API of BagiDemo: which scene shows, a way to show another and, in a stress scene, how many objects it shows.
     *
     * State: {"scene", "scenes": [..]}, the names of the active scene and of every loaded one that this build offers (DemoStressNames::IsOffered: `StressRmlUi` is
     * in the file of every build and offered only with the RmlUi host); while a stress scene with a count shows also {"count", "maxCount"}
     * (its cap in DemoStressNames, not the stress app's kMaxCount).
     *
     * Actions: {"scene", "type": "switch_scene"}, listed for each scene that does not show. PerformAction also accepts the one that shows and then
     * changes nothing; its outcome is {"scene"}. A missing field, an unknown scene or one this build does not offer is invalid_params.
     * While a stress scene with a count shows also {"count": N, "type": "set_count"}, listed for the half and the double of the count inside 1..maxCount;
     * PerformAction takes any integer in that range (another value is invalid_params; the same count is accepted and changes nothing), the outcome
     * is {"count"}. It is illegal_action in a scene that is not a stress one, as is any other unknown `type`.
     * The demo's own three scenes and a stress scene with no count (`counted` false in DemoStressNames: StressCube) have neither the `count` and `maxCount` of the state nor `set_count`,
     * which is illegal_action there.
     *
     * Reset takes no options: it shows the scene the game starts on and reloads none; a count stays.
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
        std::expected<void, ControlError> SetCount(JsonView action, JsonWriter& outcome);

        DemoGame& _game;
        uint64_t _version = 0;
    };

}  // namespace BECore::Demo
