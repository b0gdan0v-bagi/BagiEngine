#include "AppLifecycle.h"

#include <BECore/Audio/AudioManager.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/UIInput.h>
#include <BECore/Lifecycle/LifecycleEvents.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Telemetry/Telemetry.h>
#include <BECore/Text/FontAtlasLibrary.h>
#include <BECore/Time/FrameDemand.h>
#include <BECore/Time/Time.h>
#include <BECore/UI/UIBoxTextureCache.h>
#include <Events/ApplicationEvents.h>
#include <Events/InputEvents.h>

namespace BECore {

    void AppLifecycle::EnterBackground() {
        if (_inBackground) {
            return;
        }
        _inBackground = true;
        LOG_INFO("Lifecycle: entering the background");
        // The game saves first, while every service still runs
        LifecycleEvents::EnterBackgroundEvent::Emit();
        CoreManager::GetTelemetry().EnterBackground();  // after the game's handlers: what they sent is stored too
        CoreManager::GetAudio().SetSuspended(true);
        Logger::FlushOnMainThread();  // the sinks' buffers too: the file log of a process killed in the background keeps what came before
    }

    void AppLifecycle::EnterForeground(std::chrono::steady_clock::time_point now) {
        if (!_inBackground) {
            return;
        }
        _inBackground = false;
        LOG_INFO("Lifecycle: back in the foreground");
        CoreManager::GetTelemetry().EnterForeground();
        CoreManager::GetAudio().SetSuspended(false);
        CoreManager::GetTime().Rebase(now);
        CoreManager::GetFrameDemand().Request();  // the surface may be a new one, with nothing drawn into it
        LifecycleEvents::EnterForegroundEvent::Emit();
    }

    void AppLifecycle::OnLowMemory() {
        LifecycleEvents::LowMemoryEvent::Emit();
        // Each of these loads again at its next use, and waits for the GPU before it frees a texture
        const size_t resources = CoreManager::GetResourceManager().TrimCache();
        CoreManager::GetUIBoxTextureCache().Clear();
        CoreManager::GetFontAtlasLibrary().Clear();
        LOG_WARNING("Lifecycle: low memory, dropped {} unused resources, the UI box textures and the glyph atlases", resources);
    }

    uint32_t AppLifecycle::AddBackHandler(BackHandler handler) {
        return AddBack(std::move(handler), false);
    }

    uint32_t AppLifecycle::AddBackGuard(BackHandler guard) {
        return AddBack(std::move(guard), true);
    }

    uint32_t AppLifecycle::AddBack(BackHandler handler, bool guard) {
        const uint32_t id = _nextId++;
        _backHandlers.push_back(Handler{id, std::move(handler), guard});
        return id;
    }

    void AppLifecycle::RemoveBackHandler(uint32_t id) {
        for (size_t index = 0; index < _backHandlers.size(); ++index) {
            if (_backHandlers[index].id != id) {
                continue;
            }
            if (_handlingBack) {
                _backHandlers[index].id = 0;  // AskBack() walks by index: the entry is erased when OfferBack() ends
            } else {
                _backHandlers.erase(_backHandlers.begin() + static_cast<ptrdiff_t>(index));
            }
            return;
        }
    }

    bool AppLifecycle::HandleBack() {
        if (_handlingBack) {
            return false;  // a handler that presses Back again would quit the app under the press it handles
        }
        const bool taken = OfferBack();
        if (!taken) {
            LOG_INFO("Lifecycle: Back with no handler that takes it, quitting");
            ApplicationEvents::QuitEvent::Emit();
        }
        return taken;
    }

    bool AppLifecycle::OfferBack() {
        if (_handlingBack) {
            return false;
        }
        _handlingBack = true;
        UITextInput& textInput = CoreManager::GetUIInput().GetTextInput();
        // The keyboard of a phone is closed before the screen is left
        bool taken = textInput.HasFocus();
        if (taken) {
            textInput.Blur();
        } else {
            taken = CoreManager::GetUIInput().DispatchBack();
        }
        // The top as it was at the press: a handler added meanwhile is above it and waits for the next press
        const size_t count = _backHandlers.size();
        taken = taken || AskBack(count, false) || EmitBack() || AskBack(count, true);
        _handlingBack = false;
        eastl::erase_if(_backHandlers, [](const Handler& handler) { return handler.id == 0; });
        return taken;
    }

    bool AppLifecycle::AskBack(size_t count, bool guards) {
        for (size_t index = count; index > 0; --index) {
            Handler& handler = _backHandlers[index - 1];
            if (handler.id == 0 || handler.guard != guards) {
                continue;
            }
            // The call may add a handler, which moves the entries: the running closure waits outside of them
            const uint32_t id = handler.id;
            BackHandler call = std::move(handler.call);
            const bool taken = call();
            Handler& entry = _backHandlers[index - 1];
            if (entry.id == id) {
                entry.call = std::move(call);
            }
            if (taken) {
                return true;
            }
        }
        return false;
    }

    bool AppLifecycle::EmitBack() {
        _backTaken = false;
        _deliveringBack = true;
        InputEvents::BackEvent::Emit();
        _deliveringBack = false;
        return _backTaken;
    }

    bool AppLifecycle::TakeBack() {
        if (!_deliveringBack || _backTaken) {
            return false;
        }
        _backTaken = true;
        return true;
    }

    size_t AppLifecycle::GetBackHandlerCount() const {
        size_t count = 0;
        for (const Handler& handler : _backHandlers) {
            count += handler.id != 0 ? 1 : 0;
        }
        return count;
    }

    uint32_t AppLifecycle::SetLeaveGuard(LeaveGuard guard) {
        _leaveGuard = std::move(guard);
        _leaveGuardId = _nextId++;
        return _leaveGuardId;
    }

    void AppLifecycle::RemoveLeaveGuard(uint32_t id) {
        if (id == _leaveGuardId) {
            _leaveGuard = {};
            _leaveGuardId = 0;
        }
    }

    bool AppLifecycle::OfferLeave(LeaveKind kind) {
        return _leaveGuard && _leaveGuard(kind);
    }

    void AppLifecycle::RequestQuit() {
        if (!OfferLeave(LeaveKind::Quit)) {
            ApplicationEvents::QuitEvent::Emit();
        }
    }

    void AppLifecycle::Reset() {
        _leaveGuard = {};
        _leaveGuardId = 0;
        _backHandlers.clear();
        _inBackground = false;
        _handlingBack = false;
        _deliveringBack = false;
        _backTaken = false;
    }

}  // namespace BECore
