#pragma once

#include <BECore/Bindings/LinkedBindings.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Types/Types.h>
#include <expected>

namespace BECore {

    class IDeserializer;

    /**
     * @brief Reads a bindings document and links it; a refusal carries one message per problem
     *
     * Any error of @p deserializer refuses the whole document, and then nothing is linked; else the problems are those of `LinkBindings`. The read is strict about numbers and booleans, makes a
     * finding of the load diagnostics an error, runs under a `ValueLinkScope` named @p documentName and ends with `FinishLoad()`; what the deserializer collected is left in it.
     */
    [[nodiscard]] std::expected<IntrusivePtr<const LinkedBindings>, Vector<String>> ReadBindings(IDeserializer& deserializer, StringView documentName);

    /// `ReadBindings` of the config @p configName, with every problem logged. A config that is not there is a refusal, and so is an XML one whose document element is not `Bindings`
    [[nodiscard]] std::expected<IntrusivePtr<const LinkedBindings>, Vector<String>> LoadBindings(StringView configName);

}  // namespace BECore
