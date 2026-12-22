#include "WebGpuPageDevice.h"

#include <emscripten/em_js.h>

// The JavaScript half is web/webgpu_device.js
EM_JS_DEPS(bagiWebGpuPage, "$stringToUTF8");

EM_JS(void, BagiWebGpuReadPageReason, (char* buffer, int size), {
    var page = Module["bagiWebGpu"];
    var reason = !page ? "the page was linked without web/webgpu_device.js" : page.device ? "" : page.reason || "no answer of the browser yet";
    stringToUTF8(reason, buffer, size);
});

EM_JS(int, BagiWebGpuReadPageErrorCount, (), {
    var page = Module["bagiWebGpu"];
    return page ? page.errorCount : 0;
});

namespace BECore {

    namespace {

        constexpr size_t kReasonBytes = 256;

    }  // namespace

    String GetWebGpuPageDeviceReason() {
        Array<char, kReasonBytes> reason{};
        BagiWebGpuReadPageReason(reason.data(), static_cast<int>(reason.size()));
        return String(reason.data());
    }

    int GetWebGpuPageErrorCount() {
        return BagiWebGpuReadPageErrorCount();
    }

}  // namespace BECore
