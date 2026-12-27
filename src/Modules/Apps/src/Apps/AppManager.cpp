#include "AppManager.h"

#include <Apps/AppControl.h>
#include <Apps/AppsConfig.h>
#include <Apps/ReplayControl.h>
#include <Apps/SessionRecorder.h>
#include <Apps/StateDumpControl.h>
#include <BECore/Bindings/BindingSources.h>
#include <BECore/Config/ConfigManager.h>
#include <BECore/Control/ControlService.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Memory/MemTag.h>
#include <BECore/Reflection/AbstractFactory.h>
#include <BECore/Reflection/OpenDeserializer.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Widgets/WidgetManager.h>

namespace BECore {

    namespace {

        /// The level a bindings document reaches the active app by
        constexpr StringView kAppSourceName = "app";

    }  // namespace

    void AppManager::Initialize() {
        BE_PROFILE_SCOPE("AppManager::Initialize");
        RegisterAppControl(CoreManager::GetControlService());
        RegisterStateDumpControl(CoreManager::GetControlService());
        CoreManager::GetPlaySession().SetHost(this);
        _appSource = GetBindingSources().Register(kAppSourceName, [this] { return _active ? TypedRef::Of(*_active) : TypedRef{}; });

        const auto& metas = AbstractFactory<IApp>::GetInstance().GetRegisteredTypes();
        _apps.reserve(metas.size());
        for (const auto& meta : metas) {
            auto app = AbstractFactory<IApp>::GetInstance().Create(meta);
            if (!app) {
                LOG_ERROR("AppManager: failed to create IApp of type '{}'", meta.typeName);
                continue;
            }
            _apps.push_back(std::move(app));
        }

        LOG_INFO("AppManager: registered {} app(s)", _apps.size());

        if (_apps.empty()) {
            LOG_INFO("AppManager: no apps registered, nothing to activate");
            return;
        }

        PoolString defaultName;
        if (const auto deserializer = CoreManager::GetConfigManager().CreateDeserializer("AppsConfig"_intern)) {
            AppsConfig config;
            config.Deserialize(*deserializer);
            deserializer->FinishLoad();
            LogDeserializeErrors("AppsConfig", *deserializer);
            defaultName = config._defaultApp._name;
        }

        if (defaultName.Empty()) {
            defaultName = _apps.front()->GetName();
            LOG_INFO("AppManager: defaultApp not set, falling back to '{}'", defaultName.ToStringView());
        }

        SwitchTo(defaultName);
        // A Play asked for at start-up begins here, so the recording finds a running app
        CoreManager::GetPlaySession().ApplyRequests(CoreManager::GetWidgetManager().GetMode());
        StartRecordingFromCommandLine();
    }

    void AppManager::Shutdown() {
        // A quit during a Play ends it first, while the host is set: the app must not save the levels of a test Play as its own
        CoreManager::GetPlaySession().Stop();
        CoreManager::GetPlaySession().SetHost(nullptr);
        _appSource.Reset();
        if (SessionRecorder::IsInstanceCreated()) {
            SessionRecorder::GetInstance().Stop();
        }
        StopActive();
        _active.Reset();
        _selected.Reset();
        _playedApp.Reset();
        _apps.clear();
    }

    void AppManager::SwitchTo(PoolString name) {
        BE_PROFILE_SCOPE("AppManager::SwitchTo");
        if (_selected && _selected->GetName() == name) {
            return;
        }

        auto next = FindApp(name);
        if (!next) {
            LOG_ERROR("AppManager: no registered app named '{}'", name.ToStringView());
            return;
        }

        StopActive();
        _selected = std::move(next);
        if (CoreManager::GetPlaySession().IsEditing()) {
            _active.Reset();
            ShowSelectedScene();
            LOG_INFO("AppManager: selected '{}'", _selected->GetName().ToStringView());
        } else {
            ShowSelectedScene();
            ActivateSelected();
        }
    }

    void AppManager::StartPlay() {
        if (!_selected) {
            return;
        }
        _playedApp = _selected;
        if (!_selected->PlaysOpenScene()) {
            ShowSelectedScene();
        }
        ActivateSelected();
    }

    void AppManager::StopPlay() {
        if (_active && SessionRecorder::GetInstance().IsRecording()) {
            // A file is of one run of an app
            LOG_INFO("The recording ended: the app '{}' stops", _active->GetName().ToStringView());
            SessionRecorder::GetInstance().Stop();
        }
        StopActive();
        _active.Reset();
    }

    void AppManager::ScenesRestored() {
        if (_playedApp && _selected != _playedApp) {
            ShowSelectedScene();
        }
        _playedApp.Reset();
    }

    void AppManager::ShowSelectedScene() const {
        const PoolString sceneName = _selected->GetSceneName();
        if (!sceneName.Empty()) {
            CoreManager::GetSceneManager().SetActiveScene(sceneName);
        }
    }

    void AppManager::ActivateSelected() {
        _active = _selected;
        {
            BE_MEM_TAG(App);
            _active->Start();
        }

#if BE_WITH_EDITOR
        // A Start() that switched apps again has had its target activated by that inner call
        if (!_editorTools.IsActive()) {
            _editorTools.Activate(*_active, CoreManager::GetControlService());
        }
#endif

        LOG_INFO("AppManager: switched to '{}'", _active->GetName().ToStringView());
    }

    void AppManager::StopActive() {
#if BE_WITH_EDITOR
        _editorTools.Clear();  // before Stop(): no command may run in an app that is stopping
#endif
        if (_active) {
            BE_MEM_TAG(App);
            _active->Stop();
        }
    }

    void AppManager::ResetActive() {
        if (_active) {
            BE_MEM_TAG(App);
            _active->Reset();
        }
    }

    IntrusivePtr<IApp> AppManager::FindApp(PoolString name) const {
        for (const auto& app : _apps) {
            if (app && app->GetName() == name) {
                return app;
            }
        }
        return {};
    }

}  // namespace BECore
