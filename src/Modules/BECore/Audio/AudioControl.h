#pragma once

namespace BECore {

    class AudioManager;
    class ControlService;

    /**
     * @brief Registers the audio methods of the control API on @p manager, so a client sees what a game played and sets the levels.
     *
     * - `audio_state`: `voices` counts those of the effects; `recent` is the last kAudioRecentPlays requests (sounds and music), oldest first,
     *   also those that played nothing (no backend, a clip that did not load).
     * - `audio_set` answers the `levels`; an unknown bus, a volume that is not a number, a mute that is not a bool, or neither of the two is
     *   `invalid_params` and changes nothing.
     *
     * @p manager must outlive the registration (CoreManager registers its own). Registering twice replaces the handlers.
     */
    void RegisterAudioControl(ControlService& service, AudioManager& manager);

}  // namespace BECore
