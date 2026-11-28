#pragma once

#include <BECore/RefCounted/RefCounted.h>

namespace BECore {

    /**
     * @brief The platform half of `Device`: SDL's haptic and screensaver calls (`SDLDeviceBackend`), a fake in tests.
     *
     * Dumb like the clipboard's backend: `Device` clamps the values and remembers the state. Main thread only.
     */
    class IDeviceBackend : public RefCounted {
    public:
        ~IDeviceBackend() override = default;

        /// Whether the device has something that vibrates (a phone's motor, a pad's rumble)
        [[nodiscard]] virtual bool CanVibrate() = 0;

        /// Vibrates for @p seconds at @p strength (0 to 1, already clamped); a newer call replaces one that runs. False when nothing vibrated
        virtual bool Vibrate(float seconds, float strength) = 0;

        /// Keeps the screen from dimming and locking while the game runs (true), or gives the system its own timeout back
        virtual void SetKeepScreenOn(bool keepOn) = 0;
    };

}  // namespace BECore
