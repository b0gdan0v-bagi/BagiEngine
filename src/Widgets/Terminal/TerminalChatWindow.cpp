#include "TerminalChatWindow.h"

#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/EditorLayoutKind.h>
#include <Widgets/EditorLayout/EditorPanelIds.h>
#include <Widgets/ImGuiTheme.h>
#include <Widgets/Terminal/TerminalSlots.h>

namespace BECore {

    namespace {

        constexpr StringView kSourceName = "chat";
        constexpr StringView kEndedMark = " (ended)";
        constexpr StringView kFailedMark = " (failed)";
        /// For an asset that did not load: the window still opens, with the banner
        constexpr ImVec2 kFallbackWindowSize{720.0f, 360.0f};

    }  // namespace

    TerminalChatWindow::TerminalChatWindow(TerminalChats& chats, TerminalChatId id, const PanelAssetHolder& asset, bool begin)
        : _chats(chats), _id(id), _asset(asset), _model(New<TerminalChatModel>()), _beginOnUpdate(begin) {
        _layoutHandle = EditorChatWindows::GetInstance().Register(Format("###chat{}", id));
        _model->SetChat(chats, id);
        _model->Initialize();
        _sources.SetParent(&PanelDataSources::GetInstance());
        TerminalChatModel* const model = _model.Get();
        _handle = _sources.Register(kSourceName, [model] { return model->GetObject(); });
        _screen.Register(_panelSlots);
        _changes.Register(_panelSlots);
        if (begin) {
            // Taken when the screen is first drawn, which is once the program has begun
            _screen.RequestFocus();
        }
    }

    void TerminalChatWindow::Update() {
        if (_model->IsClosed()) {
            return;
        }
        if (_beginOnUpdate) {
            _beginOnUpdate = false;
            _model->BeginIfServerListens();
        }
        _model->Update();
        _screen.SetSession(_model->GetSession());
        _screen.SetAttachment(_model->GetAttachment());
        if (_model->TakeScreenFocusRequest()) {
            _screen.RequestFocus();
        }
        if (_model->TakeConsoleFocusRequest() && ImGui::GetCurrentContext() != nullptr) {
            ImGui::SetWindowFocus(EditorPanelIds::kConsoleWindow);
        }
    }

    void TerminalChatWindow::PrepareAsset() {
        if (_asset.Version() != _preparedVersion) {
            _preparedVersion = _asset.Version();
            _interpreter.Prepare(_asset.Current());
        }
    }

    void TerminalChatWindow::SyncWindowName() {
        const TerminalChatView* const chat = _chats.Find(_id);
        if (chat == nullptr) {
            return;
        }
        if (_windowName.empty() || chat->title != _shownTitle || chat->phase != _shownPhase) {
            _shownTitle = chat->title;
            _shownPhase = chat->phase;
            StringView mark;
            if (chat->phase == TerminalSessionPhase::Exited) {
                mark = kEndedMark;
            } else if (chat->phase == TerminalSessionPhase::Failed) {
                mark = kFailedMark;
            }
            // The id after `###` is the chat's for the whole run, so the dock layout finds the window again however the title changes
            _windowName = Format("{}{}###chat{}", chat->title, mark, _id);
        }
    }

    void TerminalChatWindow::DrawBanner() const {
        const Vector<PanelIssue>& issues = _asset.Issues();
        const String& failure = _asset.Failure();
        if (!failure.empty()) {
            ImGui::TextColored(GetImGuiPalette().error, "Could not reload: %s", failure.c_str());
        } else if (!issues.empty()) {
            ImGui::TextColored(GetImGuiPalette().error, "%s: %s", issues[0].where.c_str(), issues[0].message.c_str());
        }
    }

    void TerminalChatWindow::Draw(ImGuiID dockHint) {
        _dockId = 0;
        _result.Clear();
        if (_model->IsClosed() || IsPagedLayout(GetActiveEditorLayout())) {
            return;
        }
        PrepareAsset();
        SyncWindowName();
        if (!_drawn) {
            const PanelAsset* const asset = _asset.Current().Get();
            const bool sized = asset != nullptr && (asset->width > 0.0f || asset->height > 0.0f);
            ImGui::SetNextWindowSize(sized ? ImVec2(asset->width, asset->height) : kFallbackWindowSize, ImGuiCond_FirstUseEver);
            // A window the layout file does not know docks beside the one before it, or floats when that one does
            if (dockHint != 0) {
                ImGui::SetNextWindowDockID(dockHint, ImGuiCond_FirstUseEver);
            }
        }
        bool open = true;
        const bool shown = ImGui::Begin(_windowName.c_str(), &open);
        _dockId = ImGui::GetWindowDockID();
        if (shown) {
            DrawBanner();
            if (_interpreter.IsPrepared()) {
                _interpreter.Draw(_sources, _result, &_panelSlots);
            }
        }
        ImGui::End();
        _drawn = true;
        if (!open) {
            _model->RequestClose();
        }
        RunClick();
    }

    // After the window's End: a command may end the program or close the chat, which the walk must not see
    void TerminalChatWindow::RunClick() {
        if (!_result.clicked) {
            return;
        }
        if (_model->RunCommand(_result.command, _result.argument)) {
            return;
        }
        if (const EditorCommand* const command = FindEditorCommand(_result.command)) {
            EditorCommandEvent::Emit(command->id, _result.argument);
        }
    }

}  // namespace BECore
