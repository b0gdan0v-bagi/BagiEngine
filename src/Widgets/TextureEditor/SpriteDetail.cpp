#include "SpriteDetail.h"

#include <imgui_internal.h>

namespace BECore {

    namespace {

        constexpr const char* kIdScope = "spriteDetail";

        ISpriteDetail* FindSpriteDetail() {
            return SpriteDetailRegistry::GetInstance().Get();
        }

    }  // namespace

    bool DrawSpriteDetail(PoolString picture) {
        ISpriteDetail* const detail = FindSpriteDetail();
        if (detail == nullptr) {
            return false;
        }
        ImGui::PushOverrideID(ImHashStr(kIdScope));
        const bool drawn = detail->DrawSprites(picture);
        ImGui::PopID();
        return drawn;
    }

    void FocusSpriteDetail() {
        if (ISpriteDetail* const detail = FindSpriteDetail()) {
            detail->FocusSprites();
        }
    }

    void HideSpriteDetail() {
        if (ISpriteDetail* const detail = FindSpriteDetail()) {
            detail->HideSprites();
        }
    }

}  // namespace BECore
