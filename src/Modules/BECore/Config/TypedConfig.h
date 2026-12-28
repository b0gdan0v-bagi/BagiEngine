#pragma once

#include <BECore/Reflection/IDeserializer.h>
#include <BECore/Types/Types.h>
#include <expected>

/// The read of a config that holds one reflected type. A refusal names no document: the caller puts its own prefix before it
namespace BECore {

    class ConfigManager;

    /// The deserializer of the config @p configName, refused when there is none, when a cooked one does not pass `CheckCookedType` of
    /// @p typeName, or when the document element of an XML one is not @p element
    [[nodiscard]] std::expected<UniquePtr<IDeserializer>, String> OpenTypedConfig(const ConfigManager& configs, StringView configName, StringView element, StringView typeName);

    /// The content stamp of a cooked document must name @p typeName: it has no element name, and read by name another type would pass for
    /// an empty document. The refusal holds no control character of the file
    [[nodiscard]] std::expected<void, String> CheckCookedType(IDeserializer& deserializer, StringView typeName);

    /// `path: message`, the message alone for an error without a path
    [[nodiscard]] String DescribeReadError(const DeserializeError& error);

    /// One `<kind> '<documentName>': <DescribeReadError>` for every error of @p deserializer
    [[nodiscard]] Vector<String> DescribeReadErrors(const IDeserializer& deserializer, StringView kind, StringView documentName);

}  // namespace BECore
