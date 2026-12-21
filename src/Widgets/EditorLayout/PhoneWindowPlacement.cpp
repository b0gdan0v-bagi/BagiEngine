#include "PhoneWindowPlacement.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/MainWindow/IMainWindow.h>
#include <Widgets/EditorLayout/EditorLayoutKind.h>
#include <Widgets/EditorLayout/PhonePanelTable.h>
#include <Widgets/Feedback/ToastEvents.h>

namespace BECore {

    namespace {

        struct PageArea {
            PoolString currentPage;
            float barHeight = 0.0f;
        };

        PageArea& CurrentArea() {
            static PageArea area;
            return area;
        }

        constexpr ImGuiWindowFlags kPhoneWindowFlags =
            ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings;

    }  // namespace

    void SetPhonePageArea(PoolString currentPage, float barHeight) {
        PageArea& area = CurrentArea();
        area.currentPage = currentPage;
        area.barHeight = barHeight;
    }

    void ClearPhonePageArea() {
        CurrentArea() = {};
    }

    bool BeginPhonePage(PoolString panelId, PhoneWindowRole role, ImGuiWindowFlags& flags) {
        if (!IsPagedLayout(GetActiveEditorLayout())) {
            return true;
        }
        const PageArea& area = CurrentArea();
        if (GetPhonePolicy(panelId) == PhonePolicy::Hidden || (role == PhoneWindowRole::Page && panelId != area.currentPage)) {
            return false;
        }
        const ImGuiViewport* const viewport = ImGui::GetMainViewport();
        const ImVec2 pos(viewport->WorkPos.x, viewport->WorkPos.y + area.barHeight);
        const ImVec2 size(viewport->WorkSize.x, eastl::max(0.0f, viewport->WorkSize.y - area.barHeight));
        // A window that was dragged out into a window of its own comes back with the position
        ImGui::SetNextWindowViewport(viewport->ID);
        ImGui::SetNextWindowPos(pos);
        ImGui::SetNextWindowSize(size);
        const IntrusivePtr<IMainWindow>& window = CoreManager::GetMainWindow();
        const float leastHeight = ImGui::GetFontSize() * kKeyboardPageMinHeightInEm;
        if (window && window->GetKeyboardInset() > 0.0f && size.y < leastHeight) {
            ImGui::SetNextWindowContentSize(ImVec2(0.0f, leastHeight));
        }
        // A window the dock layout holds stays in its node otherwise, whatever the flags say
        ImGui::SetNextWindowDockID(0, ImGuiCond_Always);
        flags |= kPhoneWindowFlags;
        if (role == PhoneWindowRole::Page) {
            flags |= ImGuiWindowFlags_NoTitleBar;
        }
        return true;
    }

    bool RefusePanelInLayout(PoolString id, StringView title) {
        if (GetActiveEditorLayout() == EditorLayoutKind::Phone && GetPhonePolicy(id) == PhonePolicy::Hidden) {
            EditorToastEvent::Emit(ToastLevel::Info, Format("{} is not available in the Phone layout", title));
            return true;
        }
        return false;
    }

    void SetNextDesktopWindowSize(ImVec2 size) {
        if (!IsPagedLayout(GetActiveEditorLayout())) {
            ImGui::SetNextWindowSize(size, ImGuiCond_FirstUseEver);
        }
    }

    void ConstrainNextPopup() {
        if (!IsPagedLayout(GetActiveEditorLayout())) {
            return;
        }
        const ImVec2 workSize = ImGui::GetMainViewport()->WorkSize;
        const float margin = ImGui::GetFontSize() * kPhonePopupMarginEm;
        ImGui::SetNextWindowSizeConstraints(ImVec2(0.0f, 0.0f), ImVec2(eastl::max(0.0f, workSize.x - 2.0f * margin), eastl::max(0.0f, workSize.y - 2.0f * margin)));
    }

    float PhonePopupWidth(float desktopWidth) {
        if (!IsPagedLayout(GetActiveEditorLayout())) {
            return desktopWidth;
        }
        const float margin = ImGui::GetFontSize() * kPhonePopupMarginEm;
        return eastl::min(desktopWidth, eastl::max(0.0f, ImGui::GetMainViewport()->WorkSize.x - 2.0f * margin));
    }

    float PhonePopupWrapPos(float desktopWidth) {
        if (!IsPagedLayout(GetActiveEditorLayout())) {
            return desktopWidth;
        }
        return eastl::max(0.0f, PhonePopupWidth(desktopWidth) - ImGui::GetStyle().WindowPadding.x);
    }

    float PhonePopupHeight(float desktopHeight) {
        if (!IsPagedLayout(GetActiveEditorLayout())) {
            return desktopHeight;
        }
        const ImGuiViewport* const viewport = ImGui::GetMainViewport();
        const float margin = ImGui::GetFontSize() * kPhonePopupMarginEm;
        const float bottom = viewport->WorkPos.y + viewport->WorkSize.y - margin - ImGui::GetStyle().WindowPadding.y;
        return eastl::min(desktopHeight, eastl::max(ImGui::GetTextLineHeightWithSpacing(), bottom - ImGui::GetCursorScreenPos().y));
    }

}  // namespace BECore
