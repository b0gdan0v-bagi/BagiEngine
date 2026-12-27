#pragma once

#include <BECore/Control/ControlTypes.h>
#include <BECore/Types/Types.h>

namespace BECore {

    class ControlService;
    class ExportDevice;

    namespace ExportDeviceControlErrors {
        /// No run on a device has taken a picture
        inline constexpr StringView kNoScreenshot = "no_device_screenshot";
    }  // namespace ExportDeviceControlErrors

    /// The method `device_screenshot` (`.claude/rules/control-editor-api.md`), registered from `Register` to the end of the object
    class ExportDeviceControl {
    public:
        ExportDeviceControl() = default;
        ~ExportDeviceControl();

        ExportDeviceControl(const ExportDeviceControl&) = delete;
        ExportDeviceControl& operator=(const ExportDeviceControl&) = delete;

        /// Both must outlive this object
        void Register(ControlService& service, const ExportDevice& device);

    private:
        ControlService* _service = nullptr;
    };

}  // namespace BECore
