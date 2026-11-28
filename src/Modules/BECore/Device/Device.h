#pragma once

#include <BECore/Device/IDeviceBackend.h>
#include <BECore/RefCounted/IntrusivePtr.h>

namespace BECore {

    /**
     * @brief What a game asks of the device beyond the window: vibration and keeping the screen on. `CoreManager::GetDevice()`.
     *
     * The backend is the platform's (`SDL3ApplicationFabric::Create` sets `SDLDeviceBackend`); without one nothing vibrates and the screen
     * follows the system. Main thread only.
     */
    class Device {
    public:
        /// The longest vibration one call asks for, in seconds: a longer one is cut, so a wrong number cannot leave a motor running
        static constexpr float kMaxVibrateSeconds = 5.0f;

        /// Null is no device features. The screen setting is given to the new backend
        void SetBackend(IntrusivePtr<IDeviceBackend> backend);

        [[nodiscard]] const IntrusivePtr<IDeviceBackend>& GetBackend() const {
            return _backend;
        }

        [[nodiscard]] bool CanVibrate() const;

        /// Vibrates for @p seconds (0 to kMaxVibrateSeconds) at @p strength (0 to 1; NaN is none). False with no backend, nothing to
        /// vibrate, or a duration or strength of 0
        bool Vibrate(float seconds, float strength = 1.0f);

        /// SDL keeps the screen on by default (its screensaver is off while a window exists), so the default here is true too
        void SetKeepScreenOn(bool keepOn);

        [[nodiscard]] bool IsKeepScreenOn() const {
            return _keepScreenOn;
        }

    private:
        IntrusivePtr<IDeviceBackend> _backend;
        bool _keepScreenOn = true;
    };

}  // namespace BECore
