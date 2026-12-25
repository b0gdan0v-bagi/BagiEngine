#include "BindingsLibrary.h"

#include <BECore/Bindings/BindingData.h>
#include <BECore/Config/ConfigManager.h>
#include <BECore/Config/XmlDocument.h>
#include <BECore/Cook/EditableConfigs.h>
#include <BECore/File/File.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/IDeserializer.h>
#include <BECore/Reflection/SchemaHash.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Values/ValueLinkScope.h>
#include <BECore/Widgets/ContentDocuments.h>
#include <EASTL/sort.h>

namespace BECore {

    namespace {

        constexpr StringView kDocumentElement = "Bindings";
        constexpr StringView kXmlExtension = ".xml";
        constexpr StringView kEditedDocumentName = "the document";

        /// What a save of an edited document must pass: the link the runtime does at load. Kept by type, so a game's own `CookableConfig<BindingsDocument>` is checked too
        Vector<String> CheckBindingsDocument(const BindingsDocument& document) {
            const auto linked = LinkBindings(document, kEditedDocumentName);
            return linked.has_value() ? Vector<String>{} : linked.error();
        }

        constexpr StringView kNewDocumentText = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<Bindings>\n  <context ui=\"BindingUi\"/>\n  <bindings/>\n  <machines/>\n</Bindings>\n";

        // The editor opens any file whose document element is `Bindings`; no cooker claims them (the games' `.bin` are theirs). Only the lists of the root are renamed:
        // a machine added whole carries `item` elements in its own lists, which the reflected read takes as well
        const EditableConfig<BindingsDocument> kBindingsDocument{{.rootElement = kDocumentElement,
                                                                  .listElements = {{"bindings", "binding"}, {"machines", "machine"}},
                                                                  .createWord = NewContentWords::kBindings,
                                                                  .newText = kNewDocumentText,
                                                                  .newStem = "AppBindings"}};
        const ConfigCheck<BindingsDocument> kBindingsCheck{&CheckBindingsDocument};

        std::expected<IntrusivePtr<const LinkedBindings>, Vector<String>> Refuse(StringView documentName, StringView what) {
            return std::unexpected(Vector<String>{Format("Bindings '{}': {}", documentName, what)});
        }

        std::expected<IntrusivePtr<const LinkedBindings>, Vector<String>> ReadConfig(const ConfigManager& configs, StringView configName) {
            const UniquePtr<IDeserializer> deserializer = configs.CreateDeserializer(configName);
            if (!deserializer) {
                return Refuse(configName, "there is no such config");
            }
            // A cooked document has no element name: its content stamp says what it was cooked as, and read by name another type would pass for an empty document
            if (configs.IsBinaryConfig(configName)) {
                const auto stamp = ReadContentStamp(*deserializer);
                if (!stamp.has_value()) {
                    return Refuse(configName, stamp.error());
                }
                if (const StringView expected = BindingsDocument::GetStaticTypeName(); StringView(stamp->rootType) != expected) {
                    return Refuse(configName, Format("the cooked config holds a '{}', not a '{}'", stamp->rootType, expected));
                }
            } else if (const StringView element = configs.GetConfig(configName).Name(); element != kDocumentElement) {
                return Refuse(configName, Format("the document element is '{}', not '{}'", element, kDocumentElement));
            }
            return ReadBindings(*deserializer, configName);
        }

        /// Adds to @p problems what is wrong with the XML file at @p path, which is one only when its document element is a bindings document's
        void CheckBindingsFile(const Path& path, Vector<String>& problems) {
            XmlDocument document;
            if (!document.LoadFromFile(path)) {
                problems.push_back(Format("Bindings '{}': the file cannot be read as XML", path.View()));
                return;
            }
            const XmlNode root = document.GetRoot();
            if (!root || root.Name() != kDocumentElement) {
                return;
            }
            XmlDeserializer deserializer;
            if (!deserializer.LoadFromXmlNode(root)) {
                problems.push_back(Format("Bindings '{}': the document cannot be read", path.View()));
                return;
            }
            const auto linked = ReadBindings(deserializer, path.View());
            if (!linked.has_value()) {
                problems.insert(problems.end(), linked.error().begin(), linked.error().end());
            }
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
        return LoadBindings(CoreManager::GetConfigManager(), configName);
    }

    std::expected<IntrusivePtr<const LinkedBindings>, Vector<String>> LoadBindings(const ConfigManager& configs, StringView configName) {
        auto loaded = ReadConfig(configs, configName);
        if (!loaded.has_value()) {
            for (const String& problem : loaded.error()) {
                LOG_ERROR("{}", problem);
            }
        }
        return loaded;
    }

    Vector<String> CheckBindingsFolder(const Path& configFolder) {
        Vector<String> problems;
        Vector<String> files;
        const auto walked = WalkDirectory(configFolder.View(), WalkMode::Tree, [&files](StringView relativePath, FileKind kind) {
            if (kind == FileKind::File && PathExtension(relativePath) == kXmlExtension) {
                files.emplace_back(relativePath.data(), relativePath.size());
            }
            return true;
        });
        if (!walked.has_value()) {
            problems.push_back(Format("Bindings folder '{}': cannot be listed: {}", configFolder.View(), walked.error()));
        }
        eastl::sort(files.begin(), files.end());
        for (const String& file : files) {
            CheckBindingsFile(configFolder / file, problems);
        }
        return problems;
    }

}  // namespace BECore
