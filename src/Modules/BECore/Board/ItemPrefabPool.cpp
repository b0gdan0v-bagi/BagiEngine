#include "ItemPrefabPool.h"

#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Logger/LogEvent.h>
#include <BECore/Scene/Scene.h>
#include <EASTL/algorithm.h>

namespace BECore {

    namespace {

        /// True while @p node is where it was released: under @p parent, in the tree of a scene
        bool IsStillUnder(const SceneNode& node, const SceneNode* parent) {
            return node.GetParent() == parent && node.TryGetScene() != nullptr;
        }

    }  // namespace

    void ItemPrefabPool::SetNodeLoader(NodeFileLoader loader) {
        _loader = eastl::move(loader);
    }

    IntrusivePtr<SceneNode> ItemPrefabPool::Acquire(PoolString ref, SceneNode& parent) {
        Scene* const scene = parent.TryGetScene();
        if (scene == nullptr) {
            LOG_ERROR("Item prefab '{}': the parent '{}' is in no scene", ref.CStr(), parent.GetName().CStr());
            return {};
        }
        Prefab& prefab = FindOrRead(ref);
        if (!prefab.readable) {
            return {};
        }
        if (IntrusivePtr<SceneNode> kept = TakeReleased(prefab, parent)) {
            kept->SetVisible(true);
            return kept;
        }
        pugi::xml_document reference;
        reference.append_child(kNodeElementName.data()).append_attribute(kNodeRefAttribute.data()).set_value(ref.CStr());
        const auto copyKept = [&prefab](StringView /*ref*/, pugi::xml_document& out, String& /*error*/) {
            out.reset(prefab.document);
            return true;
        };
        return scene->InstantiateNode(reference.document_element(), copyKept, &parent);
    }

    void ItemPrefabPool::Release(IntrusivePtr<SceneNode> node) {
        if (!node || node->GetParent() == nullptr || node->TryGetScene() == nullptr) {
            return;
        }
        const auto found = _prefabs.find(node->GetSourceRef());
        ASSERT(found != _prefabs.end(), "ItemPrefabPool::Release() of a node that Acquire() did not give");
        if (found == _prefabs.end()) {
            return;
        }
        Vector<Released>& released = found->second->released;
        ASSERT(eastl::none_of(released.begin(), released.end(), [&node](const Released& entry) { return entry.node == node; }), "ItemPrefabPool::Release() of a node that is released already");
        node->SetVisible(false);
        const SceneNode* const parent = node->GetParent();
        released.push_back({eastl::move(node), parent});
    }

    ItemPrefabPool::Prefab& ItemPrefabPool::FindOrRead(PoolString ref) {
        UniquePtr<Prefab>& prefab = _prefabs[ref];
        if (prefab) {
            return *prefab;
        }
        prefab = MakeUnique<Prefab>();
        if (!_loader) {
            _loader = MakeFileSystemNodeLoader(CoreManager::GetFileSystem());
        }
        String error = "not a valid reference";
        prefab->readable = IsValidNodeRef(ref.ToStringView()) && _loader(ref.ToStringView(), prefab->document, error);
        if (!prefab->readable) {
            LOG_ERROR("Item prefab '{}': {}", ref.CStr(), error);
        }
        return *prefab;
    }

    IntrusivePtr<SceneNode> ItemPrefabPool::TakeReleased(Prefab& prefab, const SceneNode& parent) {
        Vector<Released>& released = prefab.released;
        // From the back, so that the gap a removal fills comes from what was looked at already
        for (size_t end = released.size(); end > 0; --end) {
            Released& entry = released[end - 1];
            const bool usable = IsStillUnder(*entry.node, entry.parent);
            if (usable && entry.parent != &parent) {
                continue;
            }
            IntrusivePtr<SceneNode> node = eastl::move(entry.node);
            if (&entry != &released.back()) {
                entry = eastl::move(released.back());
            }
            released.pop_back();
            if (usable) {
                return node;
            }
        }
        return {};
    }

}  // namespace BECore
