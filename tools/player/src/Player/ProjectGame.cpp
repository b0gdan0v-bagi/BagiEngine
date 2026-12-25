#include "ProjectGame.h"

#include <BECore/Edit/PlaySession.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Scene/SceneManager.h>
#include <Generated/ProjectGame.gen.hpp>

namespace BECore::Player {

    namespace {

        /// What the app is with no project: `NoProject` is the scene of tools/player/config/SceneConfig.xml
        struct NoProjectNames {
            static constexpr auto app = "Player"_intern;
            static constexpr auto scene = "NoProject"_intern;
        };

    }  // namespace

    ProjectGame::ProjectGame() : _name(NoProjectNames::app), _startScene(NoProjectNames::scene) {
        const FileSystem& fileSystem = CoreManager::GetFileSystem();
        const Path folder = fileSystem.GetProjectFolder().Empty() ? FindManifestRoot(fileSystem.GetContentRoots()) : fileSystem.GetProjectFolder();
        if (folder.Empty()) {
            return;
        }
        // The start-up has read an open project's manifest and the export a packaged one's, so a failure here is a file that changed since
        if (const auto manifest = ReadProjectManifest(folder)) {
            UseManifest(*manifest);
        } else {
            LOG_ERROR("Player: {}", manifest.error());
        }
    }

    PoolString ProjectGame::GetName() const {
        return _name;
    }

    PoolString ProjectGame::GetSceneName() const {
        return _startScene;
    }

    bool ProjectGame::PlaysOpenScene() const {
        return true;
    }

    void ProjectGame::Start() {
        if (const SceneManager* const scenes = CoreManager::FindSceneManager()) {
            _runStart = SceneStateSnapshot::Capture(*scenes);
        }
    }

    void ProjectGame::Stop() {
        _runStart.reset();
    }

    void ProjectGame::Reset() {
        if (_runStart) {
            CoreManager::GetPlaySession().RestartRun(*_runStart);
        }
    }

    void ProjectGame::ShowScene(PoolString name) {
        CoreManager::GetSceneManager().SetActiveScene(name);
    }

    void ProjectGame::ShowSceneNamed(const String& name) {
        // The names of the loaded scenes are in the pool already
        if (const auto scene = PoolString::Find(name)) {
            ShowScene(*scene);
        } else {
            LOG_ERROR("Player: scene '{}' not found", name);
        }
    }

    void ProjectGame::UseManifest(const ProjectManifest& manifest) {
        _name = PoolString::Intern(manifest._name);
        _startScene = manifest._startScene;
    }

}  // namespace BECore::Player
