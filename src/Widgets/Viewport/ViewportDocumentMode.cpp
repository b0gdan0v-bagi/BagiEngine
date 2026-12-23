#include "ViewportDocumentMode.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Time/FrameDemand.h>
#include <Widgets/AppDocuments/AppDocuments.h>
#include <Widgets/EditorLayout/EditorControls.h>
#include <Widgets/EditorLayout/EditorUndo.h>
#include <Widgets/Icons/IconsLucide.h>
#include <Widgets/ImGuiTheme.h>
#include <Widgets/Viewport/ViewportGizmos.h>
#include <cstdio>

namespace BECore {

    namespace {

        constexpr const char* kCloseText = "Close##viewportDocument";
        constexpr const char* kCloseLabel = ICON_LC_X " Close##viewportDocument";  // what IconTextButton draws, for the badge's width
        constexpr size_t kBadgeTextSize = 128;                                     // a longer title and name are cut

        Vec2 ScenePointAt(const Scene* scene, Vec2 target) {
            return scene != nullptr ? Vec2{scene->ScreenToSceneX(target.x), scene->ScreenToSceneY(target.y)} : target;
        }

    }  // namespace

    void ViewportDocumentMode::Refresh(ViewportInputMode inputMode) {
        IAppDocument* document = inputMode == ViewportInputMode::Edit && AppDocuments::IsInstanceCreated() ? AppDocuments::GetInstance().GetActive() : nullptr;
        if (document != nullptr && document->GetViewportTool() == nullptr) {
            document = nullptr;
        }
        if (document != _document.Get()) {
            _session.Cancel();
            _document = document;
        }
    }

    void ViewportDocumentMode::Step(const ViewportDocumentPointer& pointer) {
        if (!_document) {
            return;
        }
        if (_session.IsDragging() && ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
            _session.Cancel();
        }

        const ImGuiIO& io = ImGui::GetIO();
        ViewportToolInput input;
        input.target = pointer.frame->ToTarget(io.MousePos);
        input.targetSize = pointer.targetSize;
        input.scene = ScenePointAt(pointer.scene, input.target);
        input.positionValid = ImGui::IsMousePosValid();
        input.hovered = pointer.hovered;
        input.active = pointer.active;
        input.allowPress = pointer.allowPress;
        input.touch = io.MouseSource == ImGuiMouseSource_TouchScreen;
        input.fingerCount = pointer.fingerCount;
        for (size_t i = 0; i < kViewportToolButtonCount; ++i) {
            const int button = static_cast<int>(i);
            input.down[i] = io.MouseDown[button];
            input.clicked[i] = ImGui::IsMouseClicked(button);
            input.clicks[i] = static_cast<uint8_t>(io.MouseClickedCount[button]);
        }
        input.ctrl = io.KeyCtrl;
        input.shift = io.KeyShift;

        if (_session.Step(_document->GetViewportTool(), input)) {
            EditorUndoRegistry::GetInstance().Focus(*_document);
        }
    }

    bool ViewportDocumentMode::OfferWheel(const ViewportDocumentPointer& pointer) {
        const ImGuiIO& io = ImGui::GetIO();
        const bool turned = io.MouseWheel != 0.0f || io.MouseWheelH != 0.0f;
        if (!_document || !turned || !pointer.hovered || !pointer.allowPress) {
            return false;
        }
        AppDocumentWheelEvent event;
        event.target = pointer.frame->ToTarget(io.MousePos);
        event.targetSize = pointer.targetSize;
        event.scene = ScenePointAt(pointer.scene, event.target);
        event.notches = {io.MouseWheelH, io.MouseWheel};
        event.ctrl = io.KeyCtrl;
        event.shift = io.KeyShift;
        return _document->GetViewportTool()->OnWheel(event);
    }

    void ViewportDocumentMode::Cancel() {
        _session.Cancel();
        _document = {};
    }

    bool ViewportDocumentMode::FocusUndoTarget() {
        if (!_document) {
            return false;
        }
        EditorUndoRegistry::GetInstance().Focus(*_document);
        return true;
    }

    void ViewportDocumentMode::Draw(IRenderer& renderer, const Scene* scene) {
        if (!_document) {
            return;
        }
        IAppDocumentTool* const tool = _document->GetViewportTool();
        tool->Draw(renderer, scene);
        if (tool->NeedsFrames()) {
            CoreManager::GetFrameDemand().Need(AnimationFrameClass::Interactive);
        }
    }

    bool ViewportDocumentMode::BeginBadge(const ImVec2& imageMin, const ImVec2& imageMax) {
        if (!_document) {
            return false;
        }
        const ImGuiStyle& style = ImGui::GetStyle();
        const ImGuiPalette& palette = GetImGuiPalette();

        const StringView title = _document->GetTitle();
        const StringView name = _document->GetDocumentName();
        char text[kBadgeTextSize];
        std::snprintf(text, sizeof(text), "%.*s: %.*s", static_cast<int>(title.size()), title.data(), static_cast<int>(name.size()), name.data());

        const float height = ImGui::GetFrameHeight();
        const float closeWidth = ImGui::CalcTextSize(kCloseLabel, nullptr, true).x + style.FramePadding.x * 2.0f;
        const ImVec2 min{imageMin.x + style.WindowPadding.x, imageMax.y - style.WindowPadding.y - height};
        const ImVec2 textAt{min.x + closeWidth + style.ItemInnerSpacing.x, min.y + style.FramePadding.y};
        const ImVec2 max{textAt.x + ImGui::CalcTextSize(text).x + style.FramePadding.x, min.y + height};

        ImDrawList* const drawList = ImGui::GetWindowDrawList();
        _layers.Split(drawList, 2);
        _layers.SetCurrentChannel(drawList, 1);
        _layered = true;
        ImGui::PushClipRect(imageMin, imageMax, true);
        drawList->AddRectFilled(min, max, ImGui::ColorConvertFloat4ToU32(palette.accentMuted), style.FrameRounding);
        drawList->AddText(textAt, ImGui::ColorConvertFloat4ToU32(palette.text), text);
        const ImVec2 cursor = ImGui::GetCursorScreenPos();
        ImGui::SetCursorScreenPos(min);
        const bool closed = IconTextButton(ICON_LC_X, kCloseText, "Close the document");
        ImGui::SetCursorScreenPos(cursor);
        ImGui::PopClipRect();
        _layers.SetCurrentChannel(drawList, 0);
        return closed;
    }

    void ViewportDocumentMode::EndBadge() {
        if (_layered) {
            _layers.Merge(ImGui::GetWindowDrawList());
            _layered = false;
        }
    }

}  // namespace BECore
