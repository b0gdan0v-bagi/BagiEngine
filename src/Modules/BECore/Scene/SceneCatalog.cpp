#include "SceneCatalog.h"

#include <BECore/Edit/DrawWriteLedger.h>
#include <BECore/Edit/PlayEvents.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/Edit/SceneStateSnapshot.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/ReaderLimits.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Scene/NodeFileEdit/NodeFileFromNode.h>
#include <BECore/Scene/NodeFileImages.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneConfigWriter.h>
#include <BECore/Scene/SceneLoader.h>
#include <BECore/Scene/SceneManager.h>
#include <EASTL/algorithm.h>

namespace BECore {

    namespace {

        constexpr const char* kSceneElement = "scene";
        constexpr const char* kTypeAttribute = "type";
        constexpr const char* kNameAttribute = "name";
        constexpr const char* kViewWidthAttribute = "viewWidth";
        constexpr const char* kViewHeightAttribute = "viewHeight";
        constexpr unsigned char kFirstPrintable = ' ';
        constexpr unsigned char kDelete = 0x7f;

        void CollectRuntimeIds(const SceneNode& node, Vector<uint64_t>& out) {
            out.push_back(node.GetRuntimeId());
            for (const IntrusivePtr<SceneNode>& child : node.GetChildren()) {
                CollectRuntimeIds(*child, out);
            }
        }

        bool IsTaken(const SceneManager& scenes, StringView text) {
            // A name nobody interned yet cannot be a scene's, and a refused text must not grow the pool
            const Optional<PoolString> known = PoolString::Find(text);
            return known.has_value() && scenes.GetSceneByName(*known) != nullptr;
        }

    }  // namespace

    std::expected<PoolString, String> ValidateSceneName(const SceneManager& scenes, StringView text) {
        if (text.empty()) {
            return std::unexpected(String("Give the scene a name."));
        }
        if (text.size() > ReaderLimits::kMaxPoolStringBytes) {
            return std::unexpected(Format("A scene name is at most {} bytes: a longer one would not load back.", ReaderLimits::kMaxPoolStringBytes));
        }
        if (eastl::any_of(text.begin(), text.end(), [](char c) {
                // The bytes of a UTF-8 letter are above 0x7f: compared as signed they would look like control characters
                const auto byte = static_cast<unsigned char>(c);
                return byte < kFirstPrintable || byte == kDelete;
            })) {
            return std::unexpected(String("A scene name has no control characters."));
        }
        if (text.front() == ' ' || text.back() == ' ') {
            return std::unexpected(String("A scene name does not start or end with a space."));
        }
        if (IsTaken(scenes, text)) {
            return std::unexpected(Format("A scene named '{}' exists already.", text));
        }
        return PoolString::Intern(text);
    }

    std::expected<PoolString, String> ValidateSceneTemplate(NodeFileLoaderRef loader, StringView ref) {
        if (ref.empty()) {
            return PoolString();
        }
        if (!IsValidNodeRef(ref)) {
            return std::unexpected(NotANodeRefText(ref));
        }
        pugi::xml_document reference;
        reference.append_child(kNodeElementName.data()).append_attribute(kNodeRefAttribute.data()).set_value(String(ref).c_str());
        pugi::xml_document expanded;
        String error;
        if (!ExpandNodeReference(reference.document_element(), loader, false, expanded, error)) {
            return std::unexpected(Format("The template '{}' cannot be used: {}", ref, error));
        }
        return PoolString::Intern(ref);
    }

    IntrusivePtr<Scene> MakeNewScene(PoolString name, const Scene* like) {
        // Made as a file would make it, so no field of the scene needs a setter the editor has no other use for
        pugi::xml_document document;
        pugi::xml_node element = document.append_child(kSceneElement);
        element.append_attribute(kTypeAttribute).set_value("Scene");
        element.append_attribute(kNameAttribute).set_value(name.CStr());
        const Vec2 view = like != nullptr ? like->GetDefaultViewSize() : Vec2{};
        if (view.x > 0.0f && view.y > 0.0f) {
            element.append_attribute(kViewWidthAttribute).set_value(view.x);
            element.append_attribute(kViewHeightAttribute).set_value(view.y);
        }
        XmlDeserializer deserializer;
        auto scene = New<Scene>();
        if (deserializer.LoadFromXmlNode(XmlNode{element})) {
            deserializer.NoteKnownKey(kTypeAttribute);
            scene->Deserialize(deserializer);
            deserializer.FinishLoad();
        }
        return scene;
    }

    bool ReplaceSceneNodes(SceneManager& scenes, PoolString name, const SceneStateSnapshot& snapshot) {
        Scene* const scene = scenes.GetSceneByName(name);
        if (scene == nullptr) {
            return false;
        }
        Vector<uint64_t> old;
        CollectRuntimeIds(scene->GetRootNode(), old);
        old.erase(old.begin());  // the root stays

        ScenesWillRestoreEvent::Emit();
        CoreManager::GetDrawWriteLedger().Forget(Span<const uint64_t>(old.data(), old.size()));
        const bool complete = snapshot.RestoreByName(scenes);
        SceneEditHistory& history = CoreManager::GetSceneEditHistory();
        if (history.IsBoundTo(*scene)) {
            // The steps name nodes that are gone
            history.DropSteps();
        }
        // What the scene holds now is what the file holds
        history.MarkSaved(*scene);
        ScenesRestoredEvent::Emit();
        return complete;
    }

    bool ReloadScenesFromConfig(SceneManager& scenes) {
        NodeFileImages& images = CoreManager::GetNodeFileImages();
        Vector<NodeFileImages::Change> changes;
        images.CollectChanges(changes);
        // The load reads through the images, so the changes go in ahead of it: a refused one takes them out again
        Vector<NodeFileImages::Change> before;
        for (const NodeFileImages::Change& change : changes) {
            if (Optional<NodeFileImages::Change> image = images.CopyImage(change.ref)) {
                before.push_back(eastl::move(*image));
            }
        }
        images.Take(eastl::move(changes));
        const IntrusivePtr<SceneManager> fresh = LoadSceneManagerFromConfig(CoreManager::GetConfigManager(), images);
        if (fresh->GetScenes().empty()) {
            images.Take(eastl::move(before));
            return false;
        }

        Vector<uint64_t> old;
        for (const IntrusivePtr<Scene>& scene : scenes.GetScenes()) {
            CollectRuntimeIds(scene->GetRootNode(), old);
        }
        ScenesWillRestoreEvent::Emit();
        CoreManager::GetDrawWriteLedger().Forget(Span<const uint64_t>(old.data(), old.size()));
        CoreManager::GetSceneEditHistory().Clear();
        scenes.TakeScenes(*fresh);
        ScenesRestoredEvent::Emit();
        return true;
    }

    bool ReloadSceneFromConfig(SceneManager& scenes, PoolString name) {
        Scene* const live = scenes.GetSceneByName(name);
        if (live == nullptr) {
            return false;
        }
        SceneStateSnapshot snapshot;
        // Empty unless the live scene, which the swap keeps, holds all the file says of the scene itself: else a save would write over the rest
        String source;
        {
            // Gone before the swap, so no runtime id is held by two scenes
            const IntrusivePtr<SceneManager> fresh = LoadSceneManagerFromConfig(CoreManager::GetConfigManager(), CoreManager::GetNodeFileImages());
            const Scene* const read = fresh->GetSceneByName(name);
            if (read == nullptr) {
                return false;
            }
            live->TakeViewFields(*read);
            if (SameSceneFields(*live, *read)) {
                source = String(read->GetSourceElement());
            }
            snapshot = SceneStateSnapshot::CaptureScene(*fresh, name);
        }
        if (!ReplaceSceneNodes(scenes, name, snapshot)) {
            return false;
        }
        if (!source.empty()) {
            live->SetSourceElement(std::move(source));
        }
        return true;
    }

}  // namespace BECore
