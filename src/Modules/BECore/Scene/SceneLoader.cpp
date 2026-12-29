#include "SceneLoader.h"

#include <BECore/Config/ConfigManager.h>
#include <BECore/Config/ContentVersion.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/OpenDeserializer.h>
#include <BECore/Reflection/SchemaHash.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Scene/NodeFileImages.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneConfigWriter.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNodeInstance.h>
#include <EASTL/algorithm.h>

namespace BECore {

    namespace {

        /// The copy of @p root in @p copy, with what stands beside a document element: a read of strict layout looks there
        pugi::xml_node CopyWithSiblings(pugi::xml_node root, pugi::xml_document& copy) {
            if (root.parent().type() != pugi::node_document) {
                return copy.append_copy(root);
            }
            pugi::xml_node copied;
            for (const pugi::xml_node sibling : root.parent().children()) {
                const pugi::xml_node added = copy.append_copy(sibling);
                if (sibling == root) {
                    copied = added;
                }
            }
            return copied;
        }

    }  // namespace

    IntrusivePtr<SceneManager> LoadSceneManager(const XmlNode& configRoot, NodeFileLoaderRef loader, StringView configName, SceneLoadFindings* findings) {
        auto manager = New<SceneManager>();
        if (!configRoot) {
            return manager;
        }

        // The copy outlives the deserializer; the cached document of ConfigManager stays as it is
        pugi::xml_document expanded;
        const pugi::xml_node root = CopyWithSiblings(configRoot.GetPugiNode(), expanded);
        const NodeExpansion expansion = ExpandNodeReferences(root, loader, true);
        for (const String& error : expansion.errors) {
            LOG_ERROR("Config '{}': {}", configName, error);
        }
        for (const String& warning : expansion.warnings) {
            LOG_WARNING("Config '{}': {}", configName, warning);
        }
        if (findings != nullptr) {
            findings->expansionErrors = expansion.errors;
            findings->expansionWarnings = expansion.warnings;
        }

        XmlDeserializer deserializer;
        deserializer.SetDiagnostics(ConfigManager::GetDiagnostics());
        deserializer.SetStrictLayout(ConfigManager::IsStrictLayout());
        if (deserializer.LoadFromXmlNode(XmlNode{root})) {
            // The root's contentVersion is read by CheckContentVersion and ExpandNodeReferences, not by the reflected SceneManager
            deserializer.NoteKnownKey(kContentVersionAttribute);
            manager->Deserialize(deserializer);
            deserializer.FinishLoad();
            LogDeserializeErrors(configName, deserializer);
            LogUnknownTypes(configName, deserializer);
            if (findings != nullptr) {
                findings->errors = deserializer.GetErrors();
                findings->warnings = deserializer.GetWarnings();
            }
        }
        for (const IntrusivePtr<Scene>& scene : manager->GetScenes()) {
            if (eastl::find(expansion.cutScenes.begin(), expansion.cutScenes.end(), scene->GetName().ToStringView()) != expansion.cutScenes.end()) {
                scene->SetCutByLimit(true);
            }
            Vector<UnloadedReference> unloaded;
            for (const UnloadedReference& reference : expansion.unloaded) {
                if (StringView{reference.scene} == scene->GetName().ToStringView()) {
                    unloaded.push_back(reference);
                }
            }
            scene->SetUnloadedReferences(eastl::move(unloaded));
        }
        return manager;
    }

    IntrusivePtr<SceneManager> LoadCheckedSceneManager(const XmlNode& configRoot, NodeFileLoaderRef loader, StringView configName) {
        if (configRoot) {
            if (const auto version = CheckContentVersion(configRoot.GetPugiNode(), Format("Config '{}'", configName)); !version) {
                LOG_ERROR(version.error());
                return New<SceneManager>();
            }
        }
        return LoadSceneManager(configRoot, loader, configName);
    }

    IntrusivePtr<SceneManager> LoadSceneManagerFromBinary(IDeserializer& reader, StringView configName, SceneLoadFindings* findings) {
        auto manager = New<SceneManager>();
        const auto stamp = CheckContentStamp(reader, configName);
        if (!stamp) {
            LOG_ERROR("Config '{}': {}", configName, stamp.error());
            return manager;
        }
        if (stamp->rootType != kSceneManagerRootType) {
            LOG_ERROR("Config '{}' holds a '{}', not a '{}'", configName, stamp->rootType, kSceneManagerRootType);
            return manager;
        }
        manager->Deserialize(reader);
        reader.FinishLoad();
        LogDeserializeErrors(configName, reader);
        LogUnknownTypes(configName, reader);
        if (findings != nullptr) {
            findings->errors = reader.GetErrors();
            findings->warnings = reader.GetWarnings();
        }
        return manager;
    }

    IntrusivePtr<SceneManager> LoadSceneManagerFromConfig() {
        return LoadSceneManagerFromConfig(CoreManager::GetConfigManager(), CoreManager::GetFileSystem());
    }

    namespace {

        IntrusivePtr<SceneManager> LoadFromConfig(const ConfigManager& configs, const NodeFileLoader& nodeFiles) {
            if (configs.IsBinaryConfig(kSceneConfigName)) {
                const UniquePtr<IDeserializer> reader = configs.CreateDeserializer(kSceneConfigName);
                if (!reader) {
                    LOG_ERROR("Config '{}' cannot be read", kSceneConfigName);
                    return New<SceneManager>();
                }
                return LoadSceneManagerFromBinary(*reader, kSceneConfigName);
            }
            const XmlNode root = configs.GetConfig(kSceneConfigName);
            IntrusivePtr<SceneManager> manager = LoadCheckedSceneManager(root, nodeFiles, kSceneConfigName);
            NoteSceneSources(*manager, root.GetPugiNode());
            return manager;
        }

    }  // namespace

    IntrusivePtr<SceneManager> LoadSceneManagerFromConfig(const ConfigManager& configs, const FileSystem& fs) {
        return LoadFromConfig(configs, MakeFileSystemNodeLoader(fs));
    }

    IntrusivePtr<SceneManager> LoadSceneManagerFromConfig(const ConfigManager& configs, NodeFileImages& images) {
        return LoadFromConfig(configs, images.MakeLoader());
    }

}  // namespace BECore
