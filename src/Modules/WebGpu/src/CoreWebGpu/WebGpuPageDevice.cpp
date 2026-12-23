#include "WebGpuPageDevice.h"

#include <emscripten/em_js.h>

// The JavaScript half is web/webgpu_device.js; WebGPU.importJsDevice is of the port's library_webgpu.js
EM_JS_DEPS(bagiWebGpuPage, "$WebGPU,$UTF8ToString,$stringToUTF8");

EM_JS(WGPUDevice, BagiWebGpuImportPageDevice, (WGPUInstance instance), {
    var page = Module["bagiWebGpu"];
    return page && page.device && !page.lost ? WebGPU.importJsDevice(page.device, instance) : 0;
});

EM_JS(void, BagiWebGpuReadPageReason, (char* buffer, int size), {
    var page = Module["bagiWebGpu"];
    var reason = !page ? "the page was linked without web/webgpu_device.js" : page.lost ? page.lost : page.device ? "" : page.reason || "no answer of the browser yet";
    stringToUTF8(reason, buffer, size);
});

EM_JS(int, BagiWebGpuReadPageErrorCount, (), {
    var page = Module["bagiWebGpu"];
    return page ? page.errorCount : 0;
});

EM_JS(int, BagiWebGpuReadPageLost, (), {
    var page = Module["bagiWebGpu"];
    return page && page.lost ? 1 : 0;
});

EM_JS(void, BagiWebGpuTellPageOfTheLoss, (), {
    var tell = Module["bagiGraphicsLost"];
    if (tell) {
        tell();
    }
});

namespace BECore {

    namespace {

        constexpr size_t kReasonBytes = 256;

    }  // namespace

    WGPUDevice ImportWebGpuPageDevice(WGPUInstance instance) {
        return BagiWebGpuImportPageDevice(instance);
    }

    String GetWebGpuPageDeviceReason() {
        Array<char, kReasonBytes> reason{};
        BagiWebGpuReadPageReason(reason.data(), static_cast<int>(reason.size()));
        return String(reason.data());
    }

    int GetWebGpuPageErrorCount() {
        return BagiWebGpuReadPageErrorCount();
    }

    bool IsWebGpuPageDeviceLost() {
        return BagiWebGpuReadPageLost() != 0;
    }

    void TellWebGpuPageOfTheLoss() {
        BagiWebGpuTellPageOfTheLoss();
    }

}  // namespace BECore
