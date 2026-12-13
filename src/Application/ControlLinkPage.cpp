#include "ControlLinkPage.h"

#if BE_CONTROL_LINK

#include <RoomClient/EmscriptenRoomTransport.h>
#include <cstdlib>
#include <emscripten/em_asm.h>
#include <emscripten/em_js.h>

// The JavaScript of EM_ASM calls this runtime function; EM_ASM code does not pull it in by itself
EM_JS_DEPS(bagi_control_link, "$stringToNewUTF8");

namespace BECore {

    namespace {

        /// Takes over a text the JavaScript copied with malloc
        [[nodiscard]] String TakeCopy(void* copy) {
            char* const text = static_cast<char*>(copy);
            String result(text != nullptr ? text : "");
            std::free(text);
            return result;
        }

    }  // namespace

    Optional<ControlLinkSettings> ReadPageControlLinkSettings() {
        auto parsed = ParseControlLinkQuery(TakeCopy(EM_ASM_PTR({ return stringToNewUTF8(window.location.search); })));
        if (!parsed) {
            LOG_WARNING("Control link: {}; the page does not dial", parsed.error());
            return std::nullopt;
        }
        Optional<ControlLinkSettings> settings = std::move(*parsed);
        if (settings && settings->hosted) {
            const String protocol = TakeCopy(EM_ASM_PTR({ return stringToNewUTF8(window.location.protocol); }));
            const String host = TakeCopy(EM_ASM_PTR({ return stringToNewUTF8(window.location.host); }));
            auto address = HostedControlLinkAddress(protocol, host);
            if (!address) {
                LOG_WARNING("Control link: {}; the page does not dial", address.error());
                return std::nullopt;
            }
            settings->address = std::move(*address);
        }
        return settings;
    }

    UniquePtr<ControlLink> StartPageControlLink(ControlService& service, ControlLinkSettings settings) {
        RefuseHostFileMethods(service);
        return MakeUnique<ControlLink>(service, std::move(settings), []() -> UniquePtr<IRoomTransport> { return MakeUnique<EmscriptenRoomTransport>(ControlLink::kTransportLimits); });
    }

}  // namespace BECore

#endif  // BE_CONTROL_LINK
