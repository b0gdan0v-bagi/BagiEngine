#pragma once

#include <Apps/IApp.h>
#include <BECore/Edit/SceneStateSnapshot.h>
#include <BECore/FileSystem/ProjectFolder.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Types/Strings.h>
#include <BECore/Types/Types.h>

namespace BECore::Player {

    /**
     * @brief The one IApp of BagiPlayer: it stands for the project it runs and has no rules of its own
     *
     * What a project does is its data. Its bindings reach this object as the level `app` to switch scenes, and a control client as the
     * root of the same name (`tools/player/CLAUDE.md`).
     */
    class ProjectGame : public IApp {
        BE_CLASS(ProjectGame)
    public:
        /// Takes the manifest of the open project, else of the highest content root that has one (a package made from a project);
        /// without either the app is `Player` and shows the scene `NoProject`
        ProjectGame();
        ~ProjectGame() override = default;

        PoolString GetName() const override;
        PoolString GetSceneName() const override;
        /// A project is data: whichever scene is being edited is the one to try
        bool PlaysOpenScene() const override;
        void Start() override;
        void Stop() override;
        /// Starts the run again: every loaded scene comes back as Start() found it, the one then shown included
        void Reset() override;

        /// Shows the loaded scene @p name; an unknown one is an error of the log and changes nothing. What a binding calls
        BE_FUNCTION void ShowScene(PoolString name);

        /// The same for a control client and a script: both are refused a `PoolString` parameter, which would intern what they send
        BE_FUNCTION void ShowSceneNamed(const String& name);

        /// Stands for the project of @p manifest from now on. For a test, which cannot take a project root out of the global file system
        void UseManifest(const ProjectManifest& manifest);

    private:
        PoolString _name;
        PoolString _startScene;
        Optional<SceneStateSnapshot> _runStart;  // holds a value from a Start() until its Stop()
    };

}  // namespace BECore::Player
