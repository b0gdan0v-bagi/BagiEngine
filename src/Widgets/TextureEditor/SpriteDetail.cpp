#include "SpriteDetail.h"

#include <imgui_internal.h>

namespace BECore {

    namespace {

        constexpr const char* kIdScope = "spriteDetail";

        ISpriteDetail* FindSpriteDetail() {
            return SpriteDetailRegistry::GetInstance().Get();
        }

    }  // namespace

    SpriteDetailHandle::~SpriteDetailHandle() {
        Reset();
    }

    SpriteDetailHandle::SpriteDetailHandle(SpriteDetailHandle&& other) noexcept : _token(other._token) {
        other._token = 0;
    }

    SpriteDetailHandle& SpriteDetailHandle::operator=(SpriteDetailHandle&& other) noexcept {
        if (this != &other) {
            Reset();
            _token = other._token;
            other._token = 0;
        }
        return *this;
    }

    void SpriteDetailHandle::Reset() {
        if (_token != 0) {
            // The registry may be gone already (a test destroys it); there is then nothing to unregister
            if (SpriteDetailRegistry::IsInstanceCreated()) {
                SpriteDetailRegistry::GetInstance().Unregister(_token);
            }
            _token = 0;
        }
    }

    SpriteDetailHandle SpriteDetailRegistry::Register(ISpriteDetail& detail) {
        _detail = &detail;
        _token = _nextToken++;
        return SpriteDetailHandle(_token);
    }

    void SpriteDetailRegistry::Unregister(uint64_t token) {
        if (token == _token) {
            _detail = nullptr;
            _token = 0;
        }
    }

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
