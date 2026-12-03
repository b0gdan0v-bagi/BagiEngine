#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/RefCounted/RefCounted.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Types/Types.h>

namespace BECore {

    class SceneManager : public RefCountedAtomic {
        BE_CLASS(SceneManager)
    public:
        void Initialize();
        void UpdateAll() const;
        void DrawAll() const;

        Scene* GetActiveScene() const;

        /**
         * @brief Activate a scene by its name (Scene::GetName()).
         *
         * No-op if name is empty, already active, or unknown (logged as error). Used by GameManager to switch
         * between game-specific scenes.
         */
        void SetActiveScene(PoolString name);

        /// Find a loaded scene by name, or nullptr if missing.
        Scene* GetSceneByName(PoolString name) const;

        /// Every loaded scene, the inactive ones too, in the order they were loaded
        [[nodiscard]] Span<const IntrusivePtr<Scene>> GetScenes() const;

        /// Scene::ClearEditorFlags() of every loaded scene, the inactive ones too. The scene editor calls it when it goes away
        void ClearEditorFlags();

    private:
        /// Makes @p scene the active one and keeps Scene::IsActive() in step. @p scene may be null.
        void Activate(Scene* scene);

        BE_REFLECT_FIELD BE_FIELD_ATTRS(no_factory) Vector<IntrusivePtr<Scene>> _scenes;
        Scene* _activeScene = nullptr;
    };

}  // namespace BECore
