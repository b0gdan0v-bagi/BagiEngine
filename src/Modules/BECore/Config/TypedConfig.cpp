#include "TypedConfig.h"

#include <BECore/Config/ConfigManager.h>
#include <BECore/Reflection/SchemaHash.h>
#include <BECore/Utils/AsciiText.h>
#include <EASTL/algorithm.h>

namespace BECore {

    std::expected<UniquePtr<IDeserializer>, String> OpenTypedConfig(const ConfigManager& configs, StringView configName, StringView element, StringView typeName) {
        UniquePtr<IDeserializer> deserializer = configs.CreateDeserializer(configName);
        if (!deserializer) {
            return std::unexpected(String("there is no such config"));
        }
        if (configs.IsBinaryConfig(configName)) {
            if (const auto checked = CheckCookedType(*deserializer, typeName); !checked.has_value()) {
                return std::unexpected(checked.error());
            }
        } else if (const StringView found = configs.GetConfig(configName).Name(); found != element) {
            return std::unexpected(Format("the document element is '{}', not '{}'", found, element));
        }
        return deserializer;
    }

    std::expected<void, String> CheckCookedType(IDeserializer& deserializer, StringView typeName) {
        auto stamp = ReadContentStamp(deserializer);
        if (!stamp.has_value()) {
            return std::unexpected(std::move(stamp.error()));
        }
        String& found = stamp->rootType;
        if (StringView(found) != typeName) {
            eastl::replace_if(found.begin(), found.end(), &AsciiText::IsControl, '?');
            return std::unexpected(Format("the cooked config holds a '{}', not a '{}'", found, typeName));
        }
        return {};
    }

    String DescribeReadError(const DeserializeError& error) {
        return error.path.empty() ? error.errorMessage : Format("{}: {}", error.path, error.errorMessage);
    }

    Vector<String> DescribeReadErrors(const IDeserializer& deserializer, StringView kind, StringView documentName) {
        Vector<String> problems;
        for (const DeserializeError& error : deserializer.GetErrors()) {
            problems.push_back(Format("{} '{}': {}", kind, documentName, DescribeReadError(error)));
        }
        return problems;
    }

}  // namespace BECore
