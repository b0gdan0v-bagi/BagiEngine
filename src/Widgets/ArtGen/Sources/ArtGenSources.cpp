#include "ArtGenSources.h"

#include <BECore/File/File.h>
#include <BECore/Text/Utf8.h>
#include <Widgets/ArtGen/ArtGenSession.h>
#include <Widgets/ArtGen/ArtGenSessionControl.h>
#include <Widgets/ArtGen/Gpu/ArtGenGpuRun.h>
#include <Widgets/ArtGen/Inbox/ArtInboxServer.h>

namespace BECore {

    using namespace ArtGenControl;

    namespace {

        constexpr size_t kMaxTargetFileBytes = 1024;

        constexpr StringView kUnavailable = "unavailable";
        constexpr StringView kNotConnected = "not_connected";
        constexpr StringView kNotRunning = "not_running";
        constexpr StringView kNotInstalled = "not_installed";
        constexpr StringView kOffline = "offline";
        constexpr StringView kChecking = "checking";
        constexpr StringView kBusy = "busy";
        constexpr StringView kOff = "off";
        constexpr StringView kWeb = "web";

        constexpr StringView kNoBridge = "this editor cannot run the generation service";
        constexpr StringView kStartService = "start the generation service in the Generate panel";
        constexpr StringView kStartGenerator = "start it in the Generate panel";
        constexpr StringView kSetUpGenerator = "set it up in the Generate panel";
        constexpr StringView kInGenerate = "in the Generate panel";
        constexpr StringView kSignInInGenerate = "sign in to My GPU machine in the Generate panel";
        constexpr StringView kNoUserFolder = "this editor has no folder to keep a sign-in in";
        constexpr StringView kNoConnection = "no connection to the server";
        constexpr StringView kCiReason = "ordered on the CI's page, the editor does not ask the CI";
        constexpr StringView kNoGemini = "the generation service lists no Gemini";

        ArtGenSourceAnswer MakeSource(StringView id, StringView title) {
            ArtGenSourceAnswer source;
            source.id = String(id);
            source.title = String(title);
            return source;
        }

        void SetState(ArtGenSourceAnswer& source, StringView state, StringView reason = {}) {
            source.state = String(state);
            if (!reason.empty()) {
                source.reason = String(reason);
            }
        }

        /// A reason of the service with what the person does about it
        String WithHint(StringView reason, StringView hint) {
            return reason.empty() ? String(hint) : Format("{}: {}", reason, hint);
        }

    }  // namespace

    std::expected<Optional<ArtGenTarget>, String> ReadArtGenTarget(const Path& userDirectory) {
        const Path file = userDirectory / kArtGenTargetFile;
        if (userDirectory.Empty() || !GetFileInfo(file.View())) {
            return Optional<ArtGenTarget>();
        }
        const auto text = ReadTextFile(file.View(), kMaxTargetFileBytes);
        JsonTape tape;
        if (text && tape.Parse(Utf8::WithoutByteOrderMark(*text))) {
            const Optional<String> word = GetParamString(JsonView(tape, 0), "target");
            if (word && StringView(*word) == kArtGenGpuProvider) {
                return Optional<ArtGenTarget>(ArtGenTarget::Gpu);
            }
            if (word && StringView(*word) == kArtGenDefaultProvider) {
                return Optional<ArtGenTarget>(ArtGenTarget::Service);
            }
        }
        return std::unexpected(Format("{} says no place to make art, so none is chosen", file.View()));
    }

    std::expected<void, String> WriteArtGenTarget(const Path& userDirectory, ArtGenTarget target) {
        if (auto made = CreateDirectories(userDirectory.View()); !made) {
            return std::unexpected(made.error());
        }
        String text;
        JsonWriter writer(text);
        writer.BeginObject();
        writer.Member("target", target == ArtGenTarget::Gpu ? kArtGenGpuProvider : kArtGenDefaultProvider);
        writer.EndObject();
        text += '\n';
        return WriteFileAtomically((userDirectory / kArtGenTargetFile).View(), StringView(text));
    }

    int32_t ArtGenSession::QueueOnService(StringView provider) const {
        int32_t queue = 0;
        if (IsRunInWork() && _run.target == ArtGenTarget::Service && StringView(ProviderOfPreset(StringView(_run.presetData), StringView(_run.preset))) == provider) {
            ++queue;
        }
        for (const ArtGenSet& set : _sets) {
            if (set.target == ArtGenTarget::Service && ProviderOfSet(set) == provider) {
                queue += static_cast<int32_t>(std::count_if(set.jobs.begin(), set.jobs.end(), [](const ArtGenSetJob& job) { return job.state == ArtGenSetJobState::Pending; }));
            }
        }
        return queue;
    }

    ArtGenSourceAnswer ArtGenSession::ServiceSource(StringView id, StringView title) const {
        ArtGenSourceAnswer source = MakeSource(id, title);
        const bool connected = IsServiceConnected();
        source.answers = connected;
        source.queue = QueueOnService(id);
        if (!connected) {
            SetState(source, _localService ? kNotConnected : kUnavailable, _localService ? kStartService : kNoBridge);
            return source;
        }
        const ArtGenProvider* provider = FindProvider(id);
        if (provider != nullptr) {
            source.kinds = provider->capabilities.kinds;
        } else if (id != kArtGenDefaultProvider) {
            SetState(source, kUnavailable, kNoGemini);
            return source;
        }
        // A service that lists no providers speaks of its generator alone
        const String& state = provider != nullptr ? provider->state : _status.state;
        const String& reason = provider != nullptr ? provider->reason : _status.reason;
        SetState(source, StringView(state), StringView(reason));
        if (StringView(state) == kNotRunning) {
            source.reason = WithHint(StringView(reason), kStartGenerator);
        } else if (StringView(state) == kNotInstalled) {
            source.reason = WithHint(StringView(reason), kSetUpGenerator);
        }
        return source;
    }

    ArtGenSourceAnswer ArtGenSession::GpuSource() const {
        ArtGenSourceAnswer source = MakeSource(kArtGenGpuProvider, "My GPU machine");
        source.canBeDefault = IsGpuEnabled();
        if (!_gpu) {
            SetState(source, kUnavailable, kNoUserFolder);
            return source;
        }
        const ArtGenGpuClient& client = _gpu->client;
        const ArtGenGpuLink link = client.GetLink();

        const auto made = [this, &client](StringView kind) {
            return std::any_of(client.GetPresets().begin(), client.GetPresets().end(), [this, kind](const String& name) {
                const ArtGenPreset* preset = FindPreset(StringView(name));
                return preset != nullptr && StringView(preset->kind) == kind;
            });
        };
        for (const StringView kind : {kKindImage, kKindAudio, kKindModel}) {
            if (made(kind)) {
                source.kinds.emplace_back(kind);
            }
        }

        if (_gpu->url.empty() || link == ArtGenGpuLink::SignIn) {
            SetState(source, kArtGenGpuSignedOut);
            // Why the sign-in of this computer was not read is no instruction by itself
            source.reason = _gpu->url.empty() && !_gpu->loginNotice.empty() ? WithHint(StringView(_gpu->row.reason), kSignInInGenerate) : Format("{} {}", _gpu->row.reason, kInGenerate);
            return source;
        }
        if (link == ArtGenGpuLink::Offline) {
            SetState(source, kOffline, client.GetNotice().empty() ? kNoConnection : StringView(client.GetNotice()));
            source.answers = false;
            return source;
        }
        if (link == ArtGenGpuLink::NoOrders) {
            SetState(source, kArtGenGpuNoOrders, StringView(_gpu->row.reason));
        } else {
            switch (client.GetMachine()) {
                case ArtGenGpuMachine::Unknown:
                    SetState(source, kChecking);
                    return source;
                case ArtGenGpuMachine::Online:
                    SetState(source, kGeneratorReady, StringView(client.GetMachineNote()));
                    break;
                case ArtGenGpuMachine::Busy:
                    SetState(source, kBusy, StringView(client.GetMachineNote()));
                    break;
                case ArtGenGpuMachine::Offline:
                    SetState(source, kOff, kArtGenGpuMachineOff);
                    break;
            }
        }
        source.answers = true;
        if (_inboxServer) {
            source.queue = _inboxServer->GetOpenOrders();
        }
        return source;
    }

    ArtGenSourcesAnswer ArtGenSession::BuildSources() const {
        ArtGenSourcesAnswer answer;
        answer.target = String(GetTarget() == ArtGenTarget::Gpu ? kArtGenGpuProvider : kArtGenDefaultProvider);

        ArtGenSourceAnswer local = ServiceSource(kArtGenDefaultProvider, "This computer");
        local.canBeDefault = _localService || IsServiceConnected();
        answer.sources.push_back(std::move(local));

        answer.sources.push_back(GpuSource());

        ArtGenSourceAnswer ci = MakeSource(kArtGenCiSource, "CI");
        SetState(ci, kWeb, kCiReason);
        // What the engine's pipeline `artgen` makes
        ci.kinds = {String(kKindImage), String(kKindAudio), String(kKindModel)};
        answer.sources.push_back(std::move(ci));

        answer.sources.push_back(ServiceSource(kArtGenGeminiSource, "Gemini"));
        return answer;
    }

    std::expected<void, String> ArtGenSession::SetDefaultSource(StringView id) {
        if (id == kArtGenGpuProvider) {
            if (!IsGpuEnabled()) {
                return std::unexpected(String("My GPU machine cannot be the default: this editor has no folder to keep a sign-in in"));
            }
            SetTarget(ArtGenTarget::Gpu);
        } else if (id == kArtGenDefaultProvider) {
            if (!_localService && !IsServiceConnected()) {
                return std::unexpected(String("this computer cannot be the default: this editor cannot run the generation service and none is connected"));
            }
            SetTarget(ArtGenTarget::Service);
        } else {
            return std::unexpected(String("'target' must be \"comfyui\" or \"gpu\": the CI and Gemini cannot be the default"));
        }
        return {};
    }

    void ArtGenSession::AskSources() {
        RefreshGpuStatus();
        if (_inboxServer) {
            _inboxServer->AskList();
            AskGpuFrame();
        }
    }

    std::expected<ArtGenSourcesAnswer, ControlError> ArtGenSession::HandleSources(JsonView params) {
        if (IsGiven(params, "target")) {
            // A value that is no text is no source either
            const Optional<String> word = GetParamString(params, "target");
            if (auto set = SetDefaultSource(word ? StringView(*word) : StringView()); !set) {
                return std::unexpected(InvalidParams(set.error()));
            }
        }
        AskSources();
        return BuildSources();
    }

    void ArtGenSession::RegisterSourcesControl(ControlService& service) {
        Register<&ArtGenSession::HandleSources>(service, *this, "artgen_sources");
        service.DescribeMethod("artgen_sources",
                               ControlMethodInfo{"Where art can be made (this computer, My GPU machine, the CI, Gemini): whether each answers, what kinds it makes, its queue and which is "
                                                 "the default. Also asks the GPU server again, without waiting for it",
                                                 {ControlParamInfo{"target", "string", false, "makes it the default for runs that name none: comfyui (this computer) or gpu (My GPU machine)"}}});
    }

}  // namespace BECore
