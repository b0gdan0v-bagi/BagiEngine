/*
 * The WebGPU device of a BagiEngine page, asked for before main(): C++ cannot wait for the browser, so the answer must be there when
 * the renderer starts.
 *
 * Linked with --pre-js in a build with ENGINE_WITH_WEBGPU (cmake/BagiWeb.cmake). The C++ side is
 * src/Modules/WebGpu/src/CoreWebGpu/WebGpuPageDevice.cpp; the contract is in web/CLAUDE.md.
 *
 * Module.bagiWebGpu is the contract: device (a GPUDevice, or null), reason (why there is none), errorCount (the errors the device
 * reported that no error scope took) and lost (why the browser took the device; empty while it has not). ?webgpu=0 in the page's
 * address skips the request.
 *
 * Checked by tools/web/tests/test_webgpu_device_js.py (node, a fake navigator.gpu and timers). It names no game.
 */
(function () {
    "use strict";

    if (typeof window === "undefined" || (typeof ENVIRONMENT_IS_PTHREAD !== "undefined" && ENVIRONMENT_IS_PTHREAD)) {
        return;  // a pthread worker: the renderer is on the main thread
    }

    var kRunDependencyId = "bagi-webgpu";
    // The longest the start waits for the browser to answer
    var kRequestTimeoutMs = 5000;
    // Asked for where the adapter has them, since a device has only what was asked for: the block formats of cooked textures and the
    // timestamps of the GPU time
    var kOptionalFeatures = ["texture-compression-bc", "texture-compression-etc2", "texture-compression-astc", "timestamp-query"];
    // A broken draw repeats every frame: past this many, errors are only counted
    var kMaxErrorWarnings = 10;

    var shared = {device: null, reason: "", errorCount: 0, lost: ""};
    Module.bagiWebGpu = shared;

    function watch(device) {
        // A warning, never an error line: that fails the browser smoke, and the page may draw on
        device.addEventListener("uncapturederror", function (event) {
            event.preventDefault();
            shared.errorCount += 1;
            if (shared.errorCount <= kMaxErrorWarnings) {
                console.warn("webgpu: " + event.error.message);
            }
        });
        // The C callback of the port fires only for a device it asked for itself, not for this one, which it imports
        device.lost.then(function (info) {
            if (info.reason !== "destroyed") {
                shared.lost = "the browser took the device" + (info.message ? ": " + info.message : "");
                console.warn("webgpu: " + shared.lost);
            }
        });
    }

    function request() {
        if (new URLSearchParams(window.location.search).get("webgpu") === "0") {
            shared.reason = "switched off by ?webgpu=0";
            return;
        }
        if (typeof navigator === "undefined" || !navigator.gpu) {
            shared.reason = "the browser has no WebGPU (or the page is not a secure context)";
            return;
        }

        var settled = false;
        var timer = 0;
        addRunDependency(kRunDependencyId);

        function settle(device, reason) {
            if (settled) {
                // The start went on without it: nothing would ever use this device
                if (device) {
                    device.destroy();
                }
                return;
            }
            settled = true;
            clearTimeout(timer);
            if (device) {
                watch(device);
                shared.device = device;
            }
            shared.reason = reason;
            removeRunDependency(kRunDependencyId);
        }

        function fail(error) {
            settle(null, "the request failed: " + (error && error.message ? error.message : error));
        }

        timer = setTimeout(function () {
            settle(null, "the browser did not answer within " + kRequestTimeoutMs + " ms");
        }, kRequestTimeoutMs);

        try {
            navigator.gpu.requestAdapter({powerPreference: "high-performance"}).then(function (adapter) {
                if (!adapter) {
                    settle(null, "the browser gives no adapter");
                    return undefined;
                }
                var features = kOptionalFeatures.filter(function (name) {
                    return adapter.features.has(name);
                });
                return adapter.requestDevice({requiredFeatures: features}).then(function (device) {
                    settle(device, "");
                });
            }).catch(fail);
        } catch (error) {
            fail(error);
        }
    }

    Module.preRun = [].concat(Module.preRun || [], request);
})();
