#pragma once

#include <BECore/Device/IDeviceBackend.h>
#include <Events/SubscriptionHolder.h>

struct SDL_Haptic;

namespace BECore {

    /**
     * @brief `IDeviceBackend` over SDL: the first haptic device SDL lists for vibration (Android: the system vibrator, which needs the
     * `VIBRATE` permission of the manifest; a desktop: a pad's rumble when one is plugged in) and SDL's screensaver switch for the screen.
     *
     * The haptic subsystem starts at the first CanVibrate() or Vibrate(), so a game that never vibrates opens nothing. Closes on
     * ApplicationCleanUpEvent, before the window quits SDL. Main thread only.
     */
    class SDLDeviceBackend : public IDeviceBackend, public SubscriptionHolder {
    public:
        SDLDeviceBackend();
        ~SDLDeviceBackend() override;

        [[nodiscard]] bool CanVibrate() override;
        bool Vibrate(float seconds, float strength) override;
        void SetKeepScreenOn(bool keepOn) override;

    private:
        /// Opens the haptic once; false when there is none (asked once per run: a vibrator does not appear later on a phone)
        bool EnsureHaptic();
        void Close();

        SDL_Haptic* _haptic = nullptr;
        bool _tried = false;
        bool _subsystem = false;
    };

}  // namespace BECore
