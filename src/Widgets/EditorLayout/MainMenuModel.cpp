#include "MainMenuModel.h"

#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <Generated/MainMenuModel.gen.hpp>
#include <Widgets/AppDocuments/AppDocuments.h>
#include <Widgets/EditorLayout/AppUpdate/AppUpdater.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/EditorHost.h>
#include <Widgets/EditorLayout/EditorUndo.h>
#include <Widgets/EditorLayout/IEditorLayoutHost.h>
#include <Widgets/EditorLayout/ReleaseCheck.h>

namespace BECore {

    namespace {

        /// What the menu says of the step that runs; empty when none does
        StringView DescribeUpdateStep(AppUpdateState state) {
            switch (state) {
                case AppUpdateState::SigningIn:
                    return "Sign in with your browser...";
                case AppUpdateState::Downloading:
                    return "Downloading the update...";
                case AppUpdateState::Checking:
                    return "Checking the update...";
                case AppUpdateState::Unavailable:
                case AppUpdateState::NeedsSignIn:
                case AppUpdateState::Ready:
                case AppUpdateState::Restarting:
                    break;
            }
            return {};
        }

    }  // namespace

    TypedRef MainMenuModel::GetObject() {
        return TypedRef::Of(_view);
    }

    IEditorLayoutHost* MainMenuModel::FindHost() {
        IEditorLayoutHost* host = EditorLayoutHostRegistry::GetInstance().Get();
        const bool usable = host != nullptr && host->GetLayouts() != nullptr;
        _view.hasStore = usable;
        if (!usable) {
            _scanned = false;
            _view.layouts.clear();
            _view.hasLayouts = false;
        }
        return usable ? host : nullptr;
    }

    void MainMenuModel::Rescan(IEditorLayoutHost& host) {
        _view.layouts = host.GetLayouts()->List();
        _view.hasLayouts = !_view.layouts.empty();
        _scanned = true;
    }

    void MainMenuModel::ReadLayoutChoice() {
        IEditorLayoutHost* host = EditorLayoutHostRegistry::GetInstance().Get();
        const EditorSettings* settings = host != nullptr ? host->GetSettings() : nullptr;
        const EditorLayoutChoice choice = settings != nullptr ? settings->GetPreferences().layout : EditorLayoutChoice::Auto;
        _view.layoutIsAuto = settings != nullptr && choice == EditorLayoutChoice::Auto;
        _view.layoutIsDesktop = settings != nullptr && choice == EditorLayoutChoice::Desktop;
        _view.layoutIsPhone = settings != nullptr && choice == EditorLayoutChoice::Phone;
    }

    void MainMenuModel::ReadExportOffer() {
        if (_exportAsked) {
            return;
        }
        _exportAsked = true;
        const Optional<StringView> reason = FindEditorCommandUnavailableReason(PoolString(EditorCommandIds::kViewExport).ToStringView());
        _view.cannotExport = reason.has_value();
        if (reason) {
            _view.noExportReason.assign(reason->data(), reason->size());
        }
    }

    void MainMenuModel::FollowReleaseCheck() {
        ReleaseCheck& release = ReleaseCheck::GetInstance();
        if (!release.IsStarted()) {
            release.Start(ReadReleaseSettings(CoreManager::GetConfigManager()));
        }
        release.Update();
        _view.hasRelease = release.GetOffer() != nullptr;
        FollowUpdate(release);
    }

    void MainMenuModel::FollowUpdate(const ReleaseCheck& release) {
        const ReleaseOffer* offer = release.GetOffer();
        if (offer == nullptr) {
            return;
        }
        AppUpdater& updater = AppUpdater::GetInstance();
        updater.Offer(release.GetAddress(), *offer);
        updater.Update();
        const AppUpdateState state = updater.GetState();
        const StringView step = DescribeUpdateStep(state);
        _view.updateNeedsSignIn = state == AppUpdateState::NeedsSignIn;
        _view.canUpdate = state == AppUpdateState::Ready;
        _view.updateRunning = !step.empty();
        if (StringView(_view.updateStep) != step) {
            _view.updateStep.assign(step.data(), step.size());
        }
    }

    void MainMenuModel::Update() {
        const IUndoTarget& target = EditorUndoRegistry::GetInstance().GetTarget();
        const bool takesSteps = target.TakesSteps();
        _view.canUndo = takesSteps && target.GetHistory().CanUndo();
        _view.canRedo = takesSteps && target.GetHistory().CanRedo();

        const AppDocuments& documents = AppDocuments::GetInstance();
        _view.hasDocumentKinds = !documents.GetDocuments().empty();
        _view.documentOpen = documents.GetActive() != nullptr;
        _view.projectOpen = CoreManager::IsInstanceCreated() && !CoreManager::GetFileSystem().GetProjectFolder().Empty();

        ReadLayoutChoice();
        ReadExportOffer();
        FollowReleaseCheck();
        IEditorLayoutHost* host = FindHost();
        if (host != nullptr && !_scanned) {
            Rescan(*host);
        }
    }

    bool MainMenuModel::RunCommand(StringView id, StringView argument) {
        using namespace EditorCommandIds;
        const auto is = [id](const auto& command) { return id == command.View(); };
        if (is(kHelpOpenRelease)) {
            ReleaseCheck::GetInstance().OpenOffer();
            return true;
        }
        if (is(kHelpUpdateApp)) {
            AppUpdater::GetInstance().Advance();
            return true;
        }
        if (is(kHelpCancelUpdate)) {
            AppUpdater::GetInstance().Cancel();
            return true;
        }
        if (!is(kLayoutsMenuOpened) && !is(kLayoutsLoad) && !is(kLayoutsDelete)) {
            return false;
        }
        IEditorLayoutHost* host = FindHost();
        if (host == nullptr) {
            return true;
        }
        LayoutStore& store = *host->GetLayouts();
        if (is(kLayoutsMenuOpened)) {
            Rescan(*host);
        } else if (!argument.empty() && store.Exists(argument)) {
            if (is(kLayoutsLoad)) {
                host->LoadLayout(argument);
            } else {
                if (const auto result = store.Delete(argument); !result) {
                    LOG_WARNING("Editor: cannot delete layout '{}': {}", argument, result.error().detail);
                }
                Rescan(*host);
            }
        }
        return true;
    }

}  // namespace BECore
