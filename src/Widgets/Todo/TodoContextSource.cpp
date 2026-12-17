#include "TodoContextSource.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Logger/LogHistory.h>
#include <BECore/Logger/LogHistorySink.h>
#include <BECore/Logger/LoggerManager.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <Games/GameManager.h>
#include <Widgets/EditorLayout/GitBranch.h>
#include <Widgets/SceneEditor/ISceneEditorHost.h>
#include <Widgets/Viewport/ViewportCapture.h>

namespace BECore {

    PoolString CurrentTodoGame() {
        const IGame* game = GameManager::GetInstance().GetSelected();
        return game != nullptr ? game->GetName() : PoolString();
    }

    PoolString CurrentTodoScene() {
        const SceneManager* scenes = CoreManager::FindSceneManager();
        const Scene* scene = scenes != nullptr ? scenes->GetActiveScene() : nullptr;
        return scene != nullptr ? scene->GetName() : PoolString();
    }

    void TodoContextSource::SetAsset(String path) {
        _asset = std::move(path);
    }

    void TodoContextSource::SetHistory(LogHistory* history) {
        _history = history;
    }

    LogHistory* TodoContextSource::GetHistory() const {
        if (_history != nullptr) {
            return _history;
        }
        LogHistorySink* sink = CoreManager::GetLoggerManager().GetSink<LogHistorySink>();
        return sink != nullptr ? sink->GetHistory() : nullptr;
    }

    TodoContextInput TodoContextSource::Gather() const {
        TodoContextInput input;
        String selectedScene;
        if (ISceneEditorHost* host = SceneEditorHostRegistry::GetInstance().Get()) {
            const SceneSelectionRead selection = host->ReadSelection();
            selectedScene = selection.scene;
            if (!selection.nodes.empty()) {
                input.node = selection.nodes.back().path;
            }
        }
        input.asset = _asset;
        input.scene = selectedScene.empty() ? String(CurrentTodoScene().ToStringView()) : selectedScene;
        input.game = String(CurrentTodoGame().ToStringView());
        // A checkout switch moves them while the editor runs: never kept
        const Path start = EngineRepositoryStart();
        input.branch = ReadGitBranch(start);
        input.commit = ReadGitCommit(start);
        input.screenshot = String(GetLastViewportCapture().path.View());
        if (const LogHistory* history = GetHistory()) {
            input.log = FormatTodoLogTail(*history, kMaxTodoContextLogLines);
        }
        return input;
    }

    String TodoContextSource::GatherJson() const {
        return BuildTodoContext(Gather());
    }

}  // namespace BECore
