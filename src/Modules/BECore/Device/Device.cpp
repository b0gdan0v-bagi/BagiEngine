#include "Device.h"

namespace BECore {

    void Device::SetBackend(IntrusivePtr<IDeviceBackend> backend) {
        _backend = std::move(backend);
        if (_backend) {
            _backend->SetKeepScreenOn(_keepScreenOn);
        }
    }

    bool Device::CanVibrate() const {
        return _backend && _backend->CanVibrate();
    }

    bool Device::Vibrate(float seconds, float strength) {
        // `!(x > 0)` takes NaN with the zero and the negative
        if (!_backend || !(seconds > 0.0f) || !(strength > 0.0f)) {
            return false;
        }
        return _backend->Vibrate(eastl::min(seconds, kMaxVibrateSeconds), eastl::min(strength, 1.0f));
    }

    void Device::SetKeepScreenOn(bool keepOn) {
        _keepScreenOn = keepOn;
        if (_backend) {
            _backend->SetKeepScreenOn(keepOn);
        }
    }

}  // namespace BECore
