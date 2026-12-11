#include "PhoneWindowPlacement.h"

#include <Widgets/EditorLayout/EditorLayoutKind.h>
#include <Widgets/EditorLayout/PhonePanelTable.h>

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
        if (GetActiveEditorLayout() != EditorLayoutKind::Phone) {
            return true;
        }
        const PageArea& area = CurrentArea();
        if (GetPhonePolicy(panelId) == PhonePolicy::Hidden || (role == PhoneWindowRole::Page && panelId != area.currentPage)) {
            return false;
        }
        const ImGuiViewport* const viewport = ImGui::GetMainViewport();
        // A window that was dragged out into a window of its own comes back with the position
        ImGui::SetNextWindowViewport(viewport->ID);
        ImGui::SetNextWindowPos(ImVec2(viewport->WorkPos.x, viewport->WorkPos.y + area.barHeight));
        ImGui::SetNextWindowSize(ImVec2(viewport->WorkSize.x, eastl::max(0.0f, viewport->WorkSize.y - area.barHeight)));
        // A window the dock layout holds stays in its node otherwise, whatever the flags say
        ImGui::SetNextWindowDockID(0, ImGuiCond_Always);
        flags |= kPhoneWindowFlags;
        if (role == PhoneWindowRole::Page) {
            flags |= ImGuiWindowFlags_NoTitleBar;
        }
        return true;
    }

    void SetNextDesktopWindowSize(ImVec2 size) {
        if (GetActiveEditorLayout() != EditorLayoutKind::Phone) {
            ImGui::SetNextWindowSize(size, ImGuiCond_FirstUseEver);
        }
    }

}  // namespace BECore
