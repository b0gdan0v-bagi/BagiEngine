#pragma once

#include <BECore/Edit/PlaySession.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Scene/SceneManager.h>
#include <Common/EngineEnvironment.h>

namespace BECore::Tests {

    /// The history of the scenes is emptied and editing begins: what a case that applies or follows a node file needs of the services
    inline void BeginEditingServices() {
        CoreManager::GetSceneEditHistory().Clear();
        CoreManager::GetPlaySession().Reset();
        CoreManager::GetPlaySession().BeginEditing();
    }

    /// Takes back what a case set in the services, also when it failed half way; the scene manager goes last
    inline void EndEditingServices() {
        CoreManager::GetPlaySession().Reset();
        CoreManager::GetSceneEditHistory().Clear();
        EngineEnvironment::UseSceneManager({});
    }

}  // namespace BECore::Tests
