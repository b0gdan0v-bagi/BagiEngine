#include "BindingsLibrary.h"

#include <BECore/Bindings/BindingData.h>
#include <BECore/Config/ConfigManager.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/IDeserializer.h>
#include <BECore/Values/ValueLinkScope.h>

namespace BECore {

    namespace {

        constexpr StringView kDocumentElement = "Bindings";

        std::expected<IntrusivePtr<const LinkedBindings>, Vector<String>> Refuse(StringView documentName, StringView what) {
            return std::unexpected(Vector<String>{Format("Bindings '{}': {}", documentName, what)});
        }

        std::expected<IntrusivePtr<const LinkedBindings>, Vector<String>> ReadConfig(const ConfigManager& configs, StringView configName) {
            const UniquePtr<IDeserializer> deserializer = configs.CreateDeserializer(configName);
            if (!deserializer) {
                return Refuse(configName, "there is no such config");
            }
            // A cooked document has no element name; its content stamp says what it is
            if (!configs.IsBinaryConfig(configName)) {
                if (const StringView element = configs.GetConfig(configName).Name(); element != kDocumentElement) {
                    return Refuse(configName, Format("the document element is '{}', not '{}'", element, kDocumentElement));
                }
            }
            return ReadBindings(*deserializer, configName);
        }

    }  // namespace

    std::expected<IntrusivePtr<const LinkedBindings>, Vector<String>> ReadBindings(IDeserializer& deserializer, StringView documentName) {
        BindingsDocument document;
        // A boolean that is not one would read as false in silence, and a misspelt key would leave what it was meant to write empty
        deserializer.SetStrictValues(true);
        deserializer.SetDiagnostics(DiagnosticsMode::Error);
        {
            const ValueLinkScope scope(documentName);
            document.Deserialize(deserializer);
            deserializer.FinishLoad();
        }
        // What failed to load keeps its default, so linking a half-read document would only add noise
        if (deserializer.HasErrors()) {
            Vector<String> problems;
            for (const DeserializeError& error : deserializer.GetErrors()) {
                problems.push_back(Format("Bindings '{}': {}{}{}", documentName, error.path, error.path.empty() ? "" : ": ", error.errorMessage));
            }
            return std::unexpected(std::move(problems));
        }
        return LinkBindings(document, documentName);
    }

    std::expected<IntrusivePtr<const LinkedBindings>, Vector<String>> LoadBindings(StringView configName) {
        auto loaded = ReadConfig(CoreManager::GetConfigManager(), configName);
        if (!loaded.has_value()) {
            for (const String& problem : loaded.error()) {
                LOG_ERROR("{}", problem);
            }
        }
        return loaded;
    }

}  // namespace BECore
