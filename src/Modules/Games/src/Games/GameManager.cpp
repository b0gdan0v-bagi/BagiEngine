#include "GameManager.h"

#include <BECore/Bindings/BindingSources.h>
#include <BECore/Config/ConfigManager.h>
#include <BECore/Control/ControlService.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Memory/MemTag.h>
#include <BECore/Reflection/AbstractFactory.h>
#include <BECore/Reflection/OpenDeserializer.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Widgets/WidgetManager.h>
#include <Games/GameControl.h>
#include <Games/GamesConfig.h>
#include <Games/ReplayControl.h>
#include <Games/SessionRecorder.h>

namespace BECore {

    namespace {

        /// The level a bindings document reaches the active game by
        constexpr StringView kGameSourceName = "game";

    }  // namespace

    void GameManager::Initialize() {
        BE_PROFILE_SCOPE("GameManager::Initialize");
        RegisterGameControl(CoreManager::GetControlService());
        CoreManager::GetPlaySession().SetHost(this);
        _gameSource = GetBindingSources().Register(kGameSourceName, [this] { return _active ? TypedRef::Of(*_active) : TypedRef{}; });

        const auto& metas = AbstractFactory<IGame>::GetInstance().GetRegisteredTypes();
        _games.reserve(metas.size());
        for (const auto& meta : metas) {
            auto game = AbstractFactory<IGame>::GetInstance().Create(meta);
            if (!game) {
                LOG_ERROR("GameManager: failed to create IGame of type '{}'", meta.typeName);
                continue;
            }
            _games.push_back(std::move(game));
        }

        LOG_INFO("GameManager: registered {} game(s)", _games.size());

        if (_games.empty()) {
            LOG_INFO("GameManager: no games registered, nothing to activate");
            return;
        }

        PoolString defaultName;
        if (const auto deserializer = CoreManager::GetConfigManager().CreateDeserializer("GamesConfig"_intern)) {
            GamesConfig config;
            config.Deserialize(*deserializer);
            deserializer->FinishLoad();
            LogDeserializeErrors("GamesConfig", *deserializer);
            defaultName = config._defaultGame._name;
        }

        if (defaultName.Empty()) {
            defaultName = _games.front()->GetName();
            LOG_INFO("GameManager: defaultGame not set, falling back to '{}'", defaultName.ToStringView());
        }

        SwitchTo(defaultName);
        // A Play asked for at start-up begins here, so the recording finds a running game
        CoreManager::GetPlaySession().ApplyRequests(CoreManager::GetWidgetManager().GetMode());
        StartRecordingFromCommandLine();
    }

    void GameManager::Shutdown() {
        CoreManager::GetPlaySession().SetHost(nullptr);
        _gameSource.Reset();
        if (SessionRecorder::IsInstanceCreated()) {
            SessionRecorder::GetInstance().Stop();
        }
        StopActive();
        _active.Reset();
        _selected.Reset();
        _games.clear();
    }

    void GameManager::SwitchTo(PoolString name) {
        BE_PROFILE_SCOPE("GameManager::SwitchTo");
        if (_selected && _selected->GetName() == name) {
            return;
        }

        auto next = FindGame(name);
        if (!next) {
            LOG_ERROR("GameManager: no registered game named '{}'", name.ToStringView());
            return;
        }

        StopActive();
        _selected = std::move(next);
        if (CoreManager::GetPlaySession().IsEditing()) {
            _active.Reset();
            ShowSelectedScene();
            LOG_INFO("GameManager: selected '{}'", _selected->GetName().ToStringView());
        } else {
            ShowSelectedScene();
            ActivateSelected();
        }
    }

    void GameManager::StartPlay() {
        if (!_selected) {
            return;
        }
        if (!_selected->PlaysOpenScene()) {
            ShowSelectedScene();
        }
        ActivateSelected();
    }

    void GameManager::StopPlay() {
        if (_active && SessionRecorder::GetInstance().IsRecording()) {
            // A file is of one run of a game
            LOG_INFO("The recording ended: the game '{}' stops", _active->GetName().ToStringView());
            SessionRecorder::GetInstance().Stop();
        }
        StopActive();
        _active.Reset();
    }

    void GameManager::ShowSelectedScene() const {
        const PoolString sceneName = _selected->GetSceneName();
        if (!sceneName.Empty()) {
            CoreManager::GetSceneManager().SetActiveScene(sceneName);
        }
    }

    void GameManager::ActivateSelected() {
        _active = _selected;
        {
            BE_MEM_TAG(Game);
            _active->Start();
        }

#if BE_WITH_EDITOR
        // A Start() that switched games again has had its target activated by that inner call
        if (!_editorTools.IsActive()) {
            _editorTools.Activate(*_active, CoreManager::GetControlService());
        }
#endif

        LOG_INFO("GameManager: switched to '{}'", _active->GetName().ToStringView());
    }

    void GameManager::StopActive() {
#if BE_WITH_EDITOR
        _editorTools.Clear();  // before Stop(): no command may run in a game that is stopping
#endif
        if (_active) {
            BE_MEM_TAG(Game);
            _active->Stop();
        }
    }

    void GameManager::ResetActive() {
        if (_active) {
            BE_MEM_TAG(Game);
            _active->Reset();
        }
    }

    IntrusivePtr<IGame> GameManager::FindGame(PoolString name) const {
        for (const auto& game : _games) {
            if (game && game->GetName() == name) {
                return game;
            }
        }
        return {};
    }

}  // namespace BECore
