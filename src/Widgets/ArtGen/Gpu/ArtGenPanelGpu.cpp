// The Generate panel's side of "My GPU machine" (ArtGenPanelModel.h)

#include <BECore/Clipboard/Clipboard.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Time/FrameDemand.h>
#include <BECore/Utils/AsciiText.h>
#include <Widgets/ArtGen/ArtGenPanelModel.h>
#include <Widgets/ArtGen/ArtGenSession.h>
#include <Widgets/ArtGen/Gpu/ArtGenGpuClient.h>
#include <Widgets/ArtGen/Gpu/ArtGenGpuLogin.h>
#include <Widgets/Todo/TodoLogin.h>
#include <chrono>

namespace BECore {

    namespace {

        constexpr StringView kSignIn = "Signing in needs an address and, in the clipboard, the server's token";
        constexpr StringView kNoToken = "The clipboard holds no text: copy the token, then press Paste token";

        /// The provider a preset takes when "My GPU machine" is picked for one of another provider
        ArtGenProvider ComfyProvider(const ArtGenSession& session) {
            if (const ArtGenProvider* described = session.FindProvider(kArtGenDefaultProvider)) {
                return *described;
            }
            // Nobody describes it: nothing is held back, the run refuses what it cannot take
            ArtGenProvider provider;
            provider.name = String(kArtGenDefaultProvider);
            provider.usesWorkflows = true;
            provider.capabilities.negative = true;
            provider.capabilities.referenceWeight = true;
            provider.capabilities.maxReferences = std::numeric_limits<int32_t>::max();
            return provider;
        }

    }  // namespace

    bool ArtGenPanelModel::RunsOnGpu() const {
        const ArtGenSession& session = GetSession();
        return session.IsGpuEnabled() && session.GetTarget() == ArtGenTarget::Gpu && (_form.IsEmpty() || StringView(_form.GetProvider()) == kArtGenDefaultProvider);
    }

    void ArtGenPanelModel::PickProvider(int32_t row) {
        ArtGenSession& session = GetSession();
        const ArtGenServiceStatus& status = session.GetServiceStatus();
        _signInError.clear();
        _presetStale = true;
        _stale = true;
        if (row == _gpuRow) {
            session.SetTarget(ArtGenTarget::Gpu);
            _gpuAskedAt.reset();
            _form.SetProvider(ComfyProvider(session), status.workflows);
            return;
        }
        const bool listed = static_cast<size_t>(row) < status.providers.size();
        if (row == _comfyRow || (listed && StringView(status.providers[row].name) == kArtGenDefaultProvider)) {
            session.SetTarget(ArtGenTarget::Service);
            _form.SetProvider(ComfyProvider(session), status.workflows);
        } else if (listed) {
            _form.SetProvider(status.providers[row], status.workflows);
        }
    }

    void ArtGenPanelModel::PasteGpuToken() {
        _stale = true;
        _signInError.clear();
        const auto address = CheckArtGenGpuAddress(StringView(_view.gpu.address));
        if (!address) {
            _signInError = _view.gpu.address.empty() ? String(kSignIn) : address.error();
            return;
        }
        _paste = New<ArtGenTokenPaste>();
        _paste->address = *address;
        ClipboardCallback take = [paste = _paste](const ClipboardText& text) { paste->text = text; };
        if (_services.readClipboard) {
            _services.readClipboard(std::move(take));
        } else {
            CoreManager::GetClipboard().RequestText(std::move(take));
        }
        CoreManager::GetFrameDemand().Request();
    }

    void ArtGenPanelModel::TakePastedToken() {
        if (!_paste || !_paste->text) {
            return;
        }
        const IntrusivePtr<ArtGenTokenPaste> paste = std::exchange(_paste, {});
        _stale = true;
        // A copied line brings its end along
        const StringView token = AsciiText::TrimWhitespace(StringView(paste->text->text));
        if (paste->text->status != ClipboardStatus::Ok || token.empty()) {
            _signInError = String(kNoToken);
            return;
        }
        ArtGenSession& session = GetSession();
        if (auto signedIn = session.SignInGpu(StringView(paste->address), TodoSecret(String(token))); !signedIn) {
            _signInError = std::move(signedIn.error());
            return;
        }
        _gpuAskedAt.reset();
    }

    void ArtGenPanelModel::SignOutGpu() {
        _stale = true;
        const auto signedOut = GetSession().SignOutGpu();
        _signInError = signedOut ? String() : signedOut.error();
    }

    void ArtGenPanelModel::KeepGpuStatusFresh() {
        if (!RunsOnGpu()) {
            _gpuAskedAt.reset();
            return;
        }
        ArtGenSession& session = GetSession();
        if (session.GetGpuAddress().empty()) {
            return;
        }
        const double now = Now();
        if (!_gpuAskedAt || now - *_gpuAskedAt >= kGpuStatusSeconds) {
            _gpuAskedAt = now;
            session.RefreshGpuStatus();
        }
        // An idle editor draws no frame by itself
        const auto wait = std::chrono::duration_cast<std::chrono::steady_clock::duration>(std::chrono::duration<double>(*_gpuAskedAt + kGpuStatusSeconds - now));
        CoreManager::GetFrameDemand().WakeAt(std::chrono::steady_clock::now() + wait);
    }

    void ArtGenPanelModel::RefreshGpu() {
        const ArtGenSession& session = GetSession();
        ArtGenGpuView& view = _view.gpu;
        ArtGenRunView& run = _view.run;
        const StringView url = session.GetGpuAddress();
        if (url != StringView(_gpuAddressSeen)) {
            _gpuAddressSeen.assign(url.data(), url.size());
            // A sign-out leaves the field as it was, so the address need not be typed again
            if (!url.empty()) {
                view.address = _gpuAddressSeen;
            }
        }
        view.chosen = RunsOnGpu();
        view.signedIn = !url.empty();
        const ArtGenGpuClient* client = session.GetGpuClient();
        const ArtGenProvider* row = session.FindProvider(kArtGenGpuProvider);
        if (!view.chosen || client == nullptr || row == nullptr) {
            view.needsSignIn = false;
            view.hasNote = false;
            view.hasNotice = false;
            view.hasError = false;
            run.generateTip = "Ask the service for the images with the form as it is, saved or not (with no service yet the request waits for one)";
            run.gatedText = "Generate is off: the preset's provider is not ready (the line at the top says why)";
            return;
        }
        const ArtGenGpuLink link = client->GetLink();
        view.needsSignIn = !view.signedIn || link == ArtGenGpuLink::SignIn;
        view.signedInText = view.signedIn ? Format("Signed in to {}", url) : String();
        view.statusStyle = PanelTextStyle::Warning;
        if (!view.signedIn) {
            view.statusText = "My GPU machine: not signed in";
        } else if (link == ArtGenGpuLink::SignIn) {
            view.statusText = "My GPU machine: the server refused the token";
        } else if (link == ArtGenGpuLink::NoOrders) {
            view.statusText = "My GPU machine: the server takes no art orders yet";
        } else if (link == ArtGenGpuLink::Offline) {
            view.statusText = "My GPU machine: the server cannot be reached";
        } else {
            switch (client->GetMachine()) {
                case ArtGenGpuMachine::Online:
                    view.statusText = "My GPU machine: online";
                    view.statusStyle = PanelTextStyle::Success;
                    break;
                case ArtGenGpuMachine::Busy:
                    view.statusText = "My GPU machine: busy, orders queue up";
                    view.statusStyle = PanelTextStyle::Success;
                    break;
                case ArtGenGpuMachine::Offline:
                    view.statusText = "My GPU machine: off, orders wait for it";
                    break;
                case ArtGenGpuMachine::Unknown:
                    view.statusText = "My GPU machine";
                    view.statusStyle = PanelTextStyle::Disabled;
                    break;
            }
        }
        view.note = client->GetMachineNote();
        view.hasNote = view.signedIn && !view.note.empty();
        // Why the sign-in on disk is not used, else the trouble of the last request
        view.notice = !view.signedIn ? row->reason : (client->GetNotice().empty() ? client->GetStoreNotice() : client->GetNotice());
        view.hasNotice = !view.notice.empty();
        view.error = _signInError;
        view.hasError = !_signInError.empty();
        run.generateTip = "Order the images from My GPU machine with the form as it is, saved or not";
        run.gatedText = Format("Generate is off: {}", row->reason);
    }

}  // namespace BECore
