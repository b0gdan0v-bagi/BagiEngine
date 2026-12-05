#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/SceneNodeFiles.h>
#include <BECore/Types/Types.h>
#include <pugixml.hpp>

namespace BECore {

    /**
     * @brief Instances of node files (SceneNodeFiles.h), made once and used again
     *
     * The file of a reference is read once, and a failure is remembered too; every new instance is made from the kept document (Scene::InstantiateNode),
     * so it is generated and no Save writes it. A released instance stays a child of its parent, invisible (SceneNode::SetVisible()), and the next
     * Acquire() of its reference under that parent gives it back as it was left: whoever takes it writes what it needs. **The components of a released
     * instance still update.** An instance that left its parent or its scene is forgotten, never used again.
     *
     * Not to be called while the scene draws.
     */
    class ItemPrefabPool {
    public:
        /// Replaces the loader of the node files; the default is MakeFileSystemNodeLoader() of the engine's file system. Set it before the first Acquire(): what was read stays
        void SetNodeLoader(NodeFileLoader loader);

        /**
         * @brief A visible instance of the node file @p ref among the children of @p parent
         *
         * @return empty when the file cannot be used (one LOG_ERROR for the reference, however often it is asked) or @p parent is in no scene
         */
        [[nodiscard]] IntrusivePtr<SceneNode> Acquire(PoolString ref, SceneNode& parent);

        /// Takes back a node that Acquire() gave, once: it is hidden and kept for the next one. A null pointer and a node that left its parent or scene are let go
        void Release(IntrusivePtr<SceneNode> node);

    private:
        struct Released {
            IntrusivePtr<SceneNode> node;
            const SceneNode* parent = nullptr;  // the one it was released under; compared and never read, it may be gone
        };

        struct Prefab {
            pugi::xml_document document;  // the `<node>` of the file
            bool readable = false;
            Vector<Released> released;
        };

        Prefab& FindOrRead(PoolString ref);
        static IntrusivePtr<SceneNode> TakeReleased(Prefab& prefab, const SceneNode& parent);

        HashMap<PoolString, UniquePtr<Prefab>> _prefabs;
        NodeFileLoader _loader;  // empty until the first read, unless one was set
    };

}  // namespace BECore
