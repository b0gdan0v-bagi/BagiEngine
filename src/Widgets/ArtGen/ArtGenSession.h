#pragma once

#include <BECore/Control/ControlTypes.h>
#include <BECore/Control/JsonView.h>
#include <BECore/File/Path.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/MoveOnlyFunction.h>
#include <BECore/Utils/Singleton.h>
#include <Widgets/ArtGen/ArtGenAnswers.h>
#include <Widgets/ArtGen/ArtGenImage.h>
#include <Widgets/ArtGen/ArtGenPresetForm.h>
#include <Widgets/ArtGen/ArtGenSound.h>
#include <Widgets/ArtGen/Inbox/ArtInbox.h>
#include <Widgets/ArtGen/Provider/ArtGenPrice.h>
#include <Widgets/ArtGen/Provider/ArtGenProvider.h>
#include <Widgets/ArtGen/Reference/ArtGenReference.h>
#include <Widgets/ArtGen/Sets/ArtGenSet.h>
#include <chrono>
#include <cstdint>
#include <expected>

namespace BECore {

    class ArtGenGpuClient;
    class ControlService;
    class IArtGenGpuTransport;
    class SceneNode;
    struct ArtInboxAcceptRequest;
    struct ArtInboxAnswer;
    struct ArtInboxFound;
    class ArtInboxServer;
    class TodoSecret;
    struct ArtGenSessionGpu;
    class ArtGenOrderPictureCache;
    struct ArtGenSoundTarget;

    CORE_ENUM(ArtGenRunState, uint8_t, Idle, Queued, Running, Done, Failed, Cancelled)
    /// What the service is asked to do to the generator itself (tools/artgen/artgen_setup.py)
    CORE_ENUM(ArtGenSetupAction, uint8_t, None, Plan, Install, Start, Stop)
    CORE_ENUM(ArtGenSetupState, uint8_t, Idle, Queued, Running, Done, Failed)

    /// How long after a failed write of a set's manifest it is written again
    inline constexpr std::chrono::seconds kArtGenManifestRetry{2};

    /// The `state` of a poll that says the generator can make images (the others: `not_running`, `not_installed`)
    inline constexpr StringView kGeneratorReady = "ready";

    /// What the generation service last said about itself in a poll
    struct ArtGenServiceStatus {
        String state;  // "ready", "not_running", "not_installed" (tools/artgen/CLAUDE.md, "Generators")
        String reason;
        String generator;
        Vector<ArtGenPreset> presets;      // the game's, then the engine's starters it does not override
        Vector<ArtGenWorkflow> workflows;  // what a preset may name, with the inputs the form shows
        Vector<ArtGenProvider> providers;  // empty: a service that lists none (Provider/CLAUDE.md)
        bool startedHere = false;          // the running generator was started by a setup action, so Stop can end it
    };

    struct ArtGenVariant {
        int64_t seed = 0;
        String path;  // real path of the file the service wrote: a PNG, a FLAC for a sound or a .glb for a model
        String provenancePath;
        String kind = "image";  // "image", "audio" or "model"
        /// A file written again under the same path has another one, so a cache of a path compares both; it is not a way to name a variant
        uint64_t revision = 0;

        [[nodiscard]] bool IsAudio() const {
            return kind == kKindAudio;
        }
        [[nodiscard]] bool IsModel() const {
            return kind == kKindModel;
        }
    };

    /// One thing an install would do, as the service planned it
    struct ArtGenSetupStep {
        String what;
        String dest;
        String state;  // "present", "verify", "download", "install"
        String licence;
        int64_t size = 0;  // bytes to download
    };

    /// The service that was handed a Running action, as its `artgen_poll` names itself (`instance`). One that names none is never taken to have
    /// lost the action
    struct ArtGenHolder {
        String instance;
        double seenSeconds = 0.0;  // the session's clock at its last poll
    };

    /// One setup action (plan, install, start, stop of the generator) and what the service reported for it
    struct ArtGenSetup {
        uint32_t id = 0;
        ArtGenSetupAction action = ArtGenSetupAction::None;
        ArtGenSetupState state = ArtGenSetupState::Idle;
        String platform;
        String platformNote;
        String root;
        Vector<ArtGenSetupStep> plan;  // of the last Plan or Install
        int64_t downloadBytes = 0;
        String current;  // the step in work
        int64_t done = 0;
        int64_t total = 0;
        String log;  // the last line the service said
        String error;
        bool cancelRequested = false;
        ArtGenHolder holder;

        /// How far the step in work is, 0 to 1; none while the service reported no total
        [[nodiscard]] Optional<float> GetFraction() const {
            if (total <= 0) {
                return {};
            }
            return static_cast<float>(static_cast<double>(done) / static_cast<double>(total));
        }
    };

    /// What the files of a run on a paid provider may cost at most, USD
    struct ArtGenEstimate {
        double perImage = 0.0;
        double total = 0.0;  // of `count` files and every extra one
        int32_t count = 0;
        int32_t maxExtra = 0;  // the most files made beyond `count`
    };

    /// The money of a run on a paid provider as the service reported it (`artgen_spend_report`)
    struct ArtGenRunCost {
        Optional<ArtGenEstimate> estimate;
        Optional<double> spent;  // USD, told at the run's end
        String budgetNote;       // why a further extra file was not made; empty: none was left out for money
    };

    /// One request and what came back for it
    struct ArtGenRun {
        uint32_t id = 0;
        ArtGenRunState state = ArtGenRunState::Idle;
        String preset;      // the name; with presetData, the name of the form the draft came from
        String presetData;  // a draft sent inline (the form as it is, saved or not): the compact text of one object, keys sorted; empty: the preset by name
        String subject;
        int32_t count = 0;
        Optional<int64_t> seed;
        String outDir;   // a job of a set: where the service writes, under `artgen/out/` (`<set>/<job>`); empty: the service's own folder
        String name;     // a job of a set: the file stem of its images
        String setName;  // the set and the job this run is the work of; empty for an ordinary run
        String jobName;
        int32_t image = 0;  // the image in work, 0-based
        int32_t step = 0;
        int32_t steps = 0;
        String error;
        Vector<ArtGenVariant> variants;
        int32_t keptVariants = 0;             // the variants of the last run it started with (Request with keepVariants)
        Optional<ArtGenReference> reference;  // the picture the run starts from, sent in the request; a job of a set has its set's
        Optional<double> maxCost;             // USD: can only lower the service's limit of a run; a job of a set has none
        Optional<ArtGenRunCost> cost;         // none until the service reported money, so for good for a free run
        bool cancelRequested = false;
        ArtGenHolder holder;  // of a run of the service
        ArtGenTarget target = ArtGenTarget::Service;
        Optional<int32_t> ahead;    // on the GPU machine: orders before this one in the queue
        Optional<int32_t> percent;  // on the GPU machine: how far the order is, 0 to 100
        String note;                // on the GPU machine: what holds the order up, else what the server says of it

        /// How far the run is, 0 to 1: of an order what the server says, else the images it made itself and the step of the one in work, of its count
        [[nodiscard]] float GetFraction() const {
            if (percent) {
                return static_cast<float>(*percent) / 100.0f;
            }
            const int32_t made = static_cast<int32_t>(variants.size()) - keptVariants;
            const float perImage = steps > 0 ? static_cast<float>(step) / static_cast<float>(steps) : 0.0f;
            return count > 0 ? (static_cast<float>(made) + perImage) / static_cast<float>(count) : 0.0f;
        }
    };

    /// What EnqueueSet takes: one preset applied to a list of subjects
    struct ArtGenSetRequest {
        String preset;      // a preset name; with presetData, the name of the form the draft came from
        String presetData;  // a draft sent inline, as for ArtGenRun; empty: the preset by name
        Vector<ArtGenSubject> subjects;
        int32_t count = kArtGenSetDefaultCount;
        Optional<int64_t> seed;               // the first seed of every job; none: one is drawn and recorded, so the style of the set matches
        String name;                          // the set's folder name; empty: DefaultArtGenSetName
        String frameOf;                       // an image set whose frame this set takes over (a replacement of one of its rows); empty: its own frame
        Optional<ArtGenReference> reference;  // the picture every job starts from (the set keeps it); none: the preset's own `reference`
        Optional<String> atlas;               // an image set's atlas group; none: the preset's `atlas` at enqueue time, "": no group even when the preset has one
        Optional<ArtGenTarget> target;        // where every job runs; none: the chosen target (GetTarget())
    };

    /// What an edit of a set found: the set (or job) unknown, a pick of a seed the job has not, or a switch of a live row whose write failed
    CORE_ENUM(ArtGenSetEdit, uint8_t, Ok, NoSet, NoVariant, WriteFailed)

    /// What the write of a switch of a live row (PickVariant) answered: the acceptor's answer, or why it failed
    struct ArtGenSwitch {
        Optional<ArtGenAcceptAnswer> answer;  // the acceptor's answer; none when nothing was written (a row that is not live, or the pick it already has)
        String error;
    };

    /**
     * @brief The editor's side of the art generation contract: the request the Generate panel (or a client) makes, and what the generation
     * service (tools/artgen/artgen_bridge.py, a control API client) reports back. No ImGui: the panel draws it.
     *
     * The service pulls (src/Widgets/ArtGen/CLAUDE.md, "The contract"): it calls `artgen_poll` with its status about twice a second and
     * gets the game root, a new request once and a cancel once; it reports with `artgen_progress`, `artgen_image` and `artgen_done`. One run at
     * a time. A setup action of the generator travels the same way (`setup` in the poll's answer, `artgen_setup_report` back), never beside a run.
     * A run on "My GPU machine" never reaches the service: the session sends it through ArtGenGpuClient, which TickGpu() moves.
     * It lives as long as the program (the control API
     * cannot drop a handler, and the panel is re-created at a switch of the run mode), so the handlers capture the session, never a widget. Main thread only, like the control API.
     */
    class ArtGenSession : public Singleton<ArtGenSession> {
    public:
        /// Seconds without a poll after which the service counts as gone
        static constexpr double kServiceTimeoutSeconds = 3.0;
        static constexpr int32_t kMaxCount = 16;

        using Clock = MoveOnlyFunction<double()>;
        /// Accepts a variant as the sprite @p sprite, cut and scaled by @p plan, and, when @p node is given, puts it on that node; the answer of
        /// `artgen_accept`
        using Acceptor = std::expected<ArtGenAcceptAnswer, ControlError> (*)(const ArtGenVariant& variant, StringView sprite, const ArtGenImagePlan& plan, SceneNode* node);
        /// Accepts a sound variant as a clip at @p target, processed by @p settings, and puts it on @p node's AudioSourceComponent when given
        using SoundAcceptor = std::expected<ArtGenAcceptAnswer, ControlError> (*)(const ArtGenVariant& variant, const ArtGenSoundTarget& target, const ArtGenSoundSettings& settings, SceneNode* node);
        /// Accepts a model variant as the game's model @p name and puts it on @p node's ModelRendererComponent when given
        using ModelAcceptor = std::expected<ArtGenAcceptAnswer, ControlError> (*)(const ArtGenVariant& variant, StringView name, SceneNode* node);
        /// The frame every image of a set is cut from: the union of the drawn boxes of the PNG files @p pngFiles (real paths, all of one size)
        /// grown and scaled by @p settings. Decodes them, so it is injected like the acceptors (a fake in the tests)
        using FrameMeasurer = std::expected<ArtGenImageFrame, String> (*)(const Vector<String>& pngFiles, const ArtGenImageSettings& settings);
        /// Writes into the game's provenance file of @p name (a sprite or a clip, by @p kind) that the choice with @p seed was kept on @p date
        using Keeper = std::expected<void, ControlError> (*)(StringView kind, StringView name, int64_t seed, StringView date);
        /// Whether the game's file of @p name still is the variant whose record is @p variantProvenance (a real path); none when either record is
        /// not there to read
        using InstalledCheck = Optional<bool> (*)(StringView kind, StringView name, StringView variantProvenance);
        /// Packs the atlas group @p group once, after the rows of an Accept all that were written without packing and before the batch
        /// ends; the answer is the `atlas` of `artgen_accept_set` (`PackAtlasForControl` in the editor, a fake in the tests)
        using AtlasPacker = std::expected<ArtGenAtlasAnswer, ControlError> (*)(StringView group);
        /// Opens and closes the batch of one Accept all of images: the acceptors called between them write their files and change the library
        /// in memory only, and the end saves it once. The end's failure says the library was not saved
        using BatchBegin = void (*)();
        using BatchEnd = std::expected<void, ControlError> (*)();

        /// @param clock monotonic seconds; the default is the steady clock (a test passes its own). The editor's one session is GetInstance()
        explicit ArtGenSession(Clock clock = {});
        ~ArtGenSession() override;

        /// Registers the methods on @p service (once per service; a second call with the same service does nothing)
        void RegisterControl(ControlService& service);

        /// The real path of the game the service works for (where its presets are, `artgen/presets/`, and its sets, `artgen/out/`). The
        /// sets of the game are read from disk when the root changes (the panel calls this at every switch of the run mode: the same root
        /// changes nothing)
        void SetAppRoot(StringView root);
        [[nodiscard]] const String& GetAppRoot() const {
            return _appRoot;
        }

        /// Queues a request; the error says why not (a run in work, a bad count or preset). @p keepVariants starts the new run with the
        /// variants of the last one, so a few more can be made without losing the ones on screen (not those of a set's job: they are its row's)
        /// @p reference is the picture the images start from (it replaces the preset's own `reference` whole); the service checks it and fails the run with the reason
        /// @p maxCost (USD, 0 or more) lowers what the run may spend on a paid provider below the service's limit of a run; it never raises it
        /// @p target is where the run goes; none: GetTarget() for a comfyui preset, the service for any other
        std::expected<uint32_t, String> Request(StringView preset, StringView subject, int32_t count, Optional<int64_t> seed, bool keepVariants = false, Optional<ArtGenReference> reference = {},
                                                Optional<double> maxCost = {}, Optional<ArtGenTarget> target = {});
        /// The same with the preset's content inline (the panel's form, saved or not): the service checks it as it checks a file, and the
        /// provenance names it `draft`. @p name is the form's, for the messages; @p presetText is the draft's document as compact text with its keys
        /// sorted (`ArtGenPresetForm::ToJsonText`; it goes to the service as written); the rest is as for Request
        std::expected<uint32_t, String> RequestDraft(StringView name, StringView presetText, StringView subject, int32_t count, Optional<int64_t> seed, bool keepVariants = false,
                                                     Optional<ArtGenReference> reference = {}, Optional<double> maxCost = {}, Optional<ArtGenTarget> target = {});

        /// The panel's reference slot: one picture for the next single run, shared by the Generate and the Set tab and kept across a switch of the
        /// run mode (the session outlives the panel). A run takes it only when the panel passes it to Request; a set's job never carries it
        [[nodiscard]] const Optional<ArtGenReference>& GetReferenceSlot() const {
            return _referenceSlot;
        }
        void SetReferenceSlot(ArtGenReference reference);
        void ClearReferenceSlot();

        /// Writes @p preset as `<game root>/artgen/presets/<name>.json` (an engine starter saved under its name becomes the game's own) and
        /// shows it at once; the service checks it at its next look (asked for in the next poll). The path, or why not: a bad name, a shape
        /// that is not a preset (CheckArtGenPresetShape: @p presetText is not a JSON object too), no game root, a write that failed. @p presetText
        /// is compact text with its keys sorted, as for RequestDraft. A name that is an app preset's in other letters is refused: on Windows and
        /// macOS the two are one file
        std::expected<String, String> SavePreset(StringView name, StringView presetText);
        /// The workflow the service described by that name, or null
        [[nodiscard]] const ArtGenWorkflow* FindWorkflow(StringView name) const;
        /// The app has a preset of exactly this name: a row of the list, or a file of its `artgen/presets/`
        [[nodiscard]] bool HasAppPreset(StringView name) const;
        /// A preset of the list, the engine's too, or a file of the app is named @p name in any letter case
        [[nodiscard]] bool IsPresetNameTaken(StringView name) const;
        /// The preset the service reported by that name, or null
        [[nodiscard]] const ArtGenPreset* FindPreset(StringView name) const;
        /// The provider the service described by that name, or null
        [[nodiscard]] const ArtGenProvider* FindProvider(StringView name) const;
        /// Asks the service, or the server of an order, to stop the run; the images already made stay
        void Cancel();

        /// Gives the session "My GPU machine": @p userDirectory keeps the sign-in and the orders, @p engineFolder holds the engine's `presets/`
        /// and `workflows/`. The first call counts
        void EnableGpu(UniquePtr<IArtGenGpuTransport> transport, const Path& userDirectory, Path engineFolder);
        [[nodiscard]] bool IsGpuEnabled() const {
            return static_cast<bool>(_gpu);
        }
        /// Whether this editor can run the generation service itself, which makes it the target while nothing was chosen
        void SetLocalServiceAvailable(bool available);
        [[nodiscard]] bool IsLocalServiceAvailable() const {
            return _localService;
        }
        /// Where a comfyui preset runs when a request names no target. With "My GPU machine" enabled it is kept for this computer
        void SetTarget(ArtGenTarget target);
        [[nodiscard]] ArtGenTarget GetTarget() const;
        /// Keeps the sign-in for this and the later runs of the editor. Only the person's own act calls it: no control method takes a token
        std::expected<void, String> SignInGpu(StringView url, const TodoSecret& token);
        std::expected<void, String> SignOutGpu();
        /// Asks the server about the machine at the next TickGpu()
        void RefreshGpuStatus();
        /// Moves the order of the project and takes what came into the run; every frame, whether or not a panel is open
        void TickGpu(std::chrono::steady_clock::time_point now);
        /// When TickGpu() next has a request to start; none while only a reply or a call can move the order
        [[nodiscard]] Optional<std::chrono::steady_clock::time_point> GetNextGpuRequestTime() const;
        /// For an owner that stops calling TickGpu(): the request in flight is dropped and asked again at the next tick
        void SuspendGpu();
        /// Writes again, every kArtGenManifestRetry, the manifests that could not be written (Sets/CLAUDE.md, "The manifest"); every frame.
        /// The first call that finds one starts the wait. Allocates nothing while every manifest is written
        void RetryUnsavedSets(std::chrono::steady_clock::time_point now);
        /// When RetryUnsavedSets() next writes; none while there is nothing to write
        [[nodiscard]] Optional<std::chrono::steady_clock::time_point> GetNextManifestRetry() const {
            return _manifestRetry;
        }
        /// The client of "My GPU machine" (link, machine, order); null before EnableGpu()
        [[nodiscard]] const ArtGenGpuClient* GetGpuClient() const;
        /// What the session's orders remember of their pictures; null before EnableGpu()
        [[nodiscard]] const ArtGenOrderPictureCache* GetGpuPictureCache() const;
        /// The address signed in to; empty while signed out
        [[nodiscard]] StringView GetGpuAddress() const;

        /// Asks the service to plan, install, start or stop the generator (the panel's Set up / Start / Stop); refused while a setup action or a
        /// run is in work. An install is asked only after the owner saw the plan: the service downloads without asking again
        std::expected<uint32_t, String> RequestSetup(ArtGenSetupAction action);
        /// Asks the service to stop an install; what is downloaded stays and the next install resumes
        void CancelSetup();
        /// Asks the service to exit (the panel's Disconnect): the next poll answers `shutdown`, and from then the service counts as gone; a run or
        /// a setup action in work ends there (the service cancels it and says nothing more)
        void RequestServiceStop();

        /// Forgets the last setup action (a plan the owner turned down, an old error); nothing while one is in work
        void ClearSetup();
        [[nodiscard]] const ArtGenSetup& GetSetup() const {
            return _setup;
        }
        [[nodiscard]] bool IsSetupBusy() const {
            return _setup.state == ArtGenSetupState::Queued || _setup.state == ArtGenSetupState::Running;
        }

        /// What `artgen_accept` and the panel's Accept run (ArtGenAccept.h in the editor; a fake in the tests); without one `artgen_accept` fails
        void SetAcceptor(Acceptor acceptor) {
            _acceptor = acceptor;
        }
        /// What a sound variant's Accept runs (ArtGenAccept.h in the editor; a fake in the tests)
        void SetSoundAcceptor(SoundAcceptor acceptor) {
            _soundAcceptor = acceptor;
        }
        /// What a model variant's Accept runs (ArtGenModelAccept.h in the editor; a fake in the tests)
        void SetModelAcceptor(ModelAcceptor acceptor) {
            _modelAcceptor = acceptor;
        }
        /// What Keep runs for each row it keeps, before the manifest changes (ArtGenAccept.h in the editor; a fake in the tests)
        void SetKeeper(Keeper keeper) {
            _keeper = keeper;
        }
        /// What Keep and a pick of a live row's own seed ask before they trust the row's pick (ArtGenAccept.h in the editor; a fake in the
        /// tests). With none installed the app is taken to hold it
        void SetInstalledCheck(InstalledCheck check) {
            _installedCheck = check;
        }
        /// What an Accept all of a set with an atlas group packs it with, once after the rows. With none installed each row packs through its
        /// own acceptor and the answer's `atlas` stays absent
        void SetAtlasPacker(AtlasPacker packer) {
            _atlasPacker = packer;
        }
        /// What the first Accept all of an image set measures its frame with (ArtGenAccept.h in the editor; a fake in the tests)
        void SetFrameMeasurer(FrameMeasurer measurer) {
            _frameMeasurer = measurer;
        }
        /// The batch an Accept all of images runs its acceptors inside (ArtGenAccept.h in the editor; fakes in the tests). Both hooks must be
        /// given for a batch; a null one leaves every accept saving the library itself and every row marked as soon as it is written
        void SetAcceptBatch(BatchBegin begin, BatchEnd end) {
            _batchBegin = begin;
            _batchEnd = end;
        }
        /// The node "Use on selected" puts the sprite on (the scene editor's primary selection); null for none. Held, so it is checked alive
        /// in the active scene before use
        void SetSelectedNode(IntrusivePtr<SceneNode> node);
        /// The selected node when it is still in the tree of the active scene, else null
        [[nodiscard]] SceneNode* GetSelectedNodeIfAlive() const;
        /// The variant of the current run with @p seed, or null
        [[nodiscard]] const ArtGenVariant* FindVariant(int64_t seed) const;
        /// The image settings of the current run's preset: a draft's own `accept` (none: the defaults), else the saved preset's by name;
        /// a malformed key is the defaults
        [[nodiscard]] ArtGenImageSettings ImageSettingsOfRun() const;
        /// The atlas group of the current run's preset (the same preset lookup as ImageSettingsOfRun()); empty when it names none
        [[nodiscard]] String AtlasOfRun() const;
        /// Accepts the variant @p seed as @p sprite, and puts it on the selected node when @p useOnSelected. The image is processed by
        /// @p settings (the panel's form), or by ImageSettingsOfRun() when null; a single image has no frame of a set, so it is trimmed on its own.
        /// The sprite joins the atlas group @p atlas and the group is packed (`ArtGenImagePlan::atlas`); null is AtlasOfRun(), "" no group
        std::expected<ArtGenAcceptAnswer, ControlError> Accept(int64_t seed, StringView sprite, bool useOnSelected, const ArtGenImageSettings* settings = nullptr, const String* atlas = nullptr);
        /// Accepts the sound variant @p seed as a clip at @p target, processed by @p settings; on the selected node's AudioSourceComponent
        /// when @p useOnSelected
        std::expected<ArtGenAcceptAnswer, ControlError> AcceptSound(int64_t seed, const ArtGenSoundTarget& target, const ArtGenSoundSettings& settings, bool useOnSelected);
        /// Accepts the model variant @p seed as the model @p name; on the selected node's ModelRendererComponent when @p useOnSelected
        std::expected<ArtGenAcceptAnswer, ControlError> AcceptModel(int64_t seed, StringView name, bool useOnSelected);

        /// The art of the app that has arrived from every source (Inbox/CLAUDE.md). Read from disk at a change of the app root and again,
        /// here, after a run or a set job ended; else nothing is read
        [[nodiscard]] ArtInbox& GetInbox();
        /// Gives the inbox its reader of the server of "My GPU machine" (Inbox/CLAUDE.md, "The server's orders"); the first call counts
        void EnableArtInboxServer(UniquePtr<IArtGenGpuTransport> transport, const Path& userDirectory);
        /// Moves that reader, for the project of the inbox and the address signed in to; every frame, whether or not a panel is open
        void TickArtInbox(std::chrono::steady_clock::time_point now);
        /// Null before EnableArtInboxServer()
        [[nodiscard]] ArtInboxServer* GetArtInboxServer() const {
            return _inboxServer.get();
        }
        /// Chooses, rejects or takes back (@p seed none: the whole order). A choice of a row of a set is its pick, so a live row switches
        /// the app (PickVariant)
        std::expected<void, ControlError> SetInboxChoice(StringView order, Optional<int64_t> seed, ArtInboxChoice choice);
        /// Accepts the variant @p seed of an inbox order through the acceptors of Accept (a row of a set image: its set's frame, the
        /// manifest untouched); it becomes the chosen one
        std::expected<ArtGenAcceptAnswer, ControlError> AcceptInboxVariant(StringView order, int64_t seed, const ArtInboxAcceptRequest& request);

        [[nodiscard]] bool IsServiceConnected() const;
        [[nodiscard]] const ArtGenServiceStatus& GetServiceStatus() const {
            return _status;
        }
        [[nodiscard]] const ArtGenRun& GetRun() const {
            return _run;
        }
        /// The last ordinary run: `GetRun()` while that is one, else the one a set's job replaced, in any later frame too
        [[nodiscard]] const ArtGenRun& GetSingleRun() const {
            return _run.setName.empty() ? _run : _lastSingleRun;
        }
        /// A run is in work, or a set has a job to do that does not wait for a provider the polling service says is not ready: an ordinary run,
        /// a request and a setup action are refused meanwhile
        [[nodiscard]] bool IsBusy() const;
        /// A run is Queued or Running (a set that only has Pending jobs is busy, but has no run to cancel)
        [[nodiscard]] bool IsRunInWork() const {
            return _run.state == ArtGenRunState::Queued || _run.state == ArtGenRunState::Running;
        }
        /// A run of the Generate tab is in work: not the job of a set (that one is the Set tab's, and its Cancel is there)
        [[nodiscard]] bool IsSingleRunInWork() const {
            return IsRunInWork() && _run.setName.empty();
        }
        /// The service polls and says its generator, the default provider's, is ready
        [[nodiscard]] bool IsGeneratorReady() const;
        /// The service polls and a run on the provider @p name may start (Provider/CLAUDE.md, "Readiness")
        [[nodiscard]] bool IsProviderReady(StringView name) const;
        /// The provider of a preset: of a draft's @p presetData what it names, else of the saved one by @p preset; the default one when unknown
        [[nodiscard]] String ProviderOfPreset(StringView presetData, StringView preset) const;
        /// The same for a set, with nothing parsed: the view lives as long as the set and the catalog
        [[nodiscard]] StringView ProviderOfSet(const ArtGenSet& set) const;
        /// A waiting job of @p set may start as far as the polls tell: the provider of its preset is known and ready
        [[nodiscard]] bool CanStartJobOf(const ArtGenSet& set) const;

        /// What @p runs runs of @p files files of the form's preset may cost, each sent as Generate sends it (by name when saved and unchanged,
        /// else as a draft) with @p sent as its reference, or the preset's own when null. None for a free one (Provider/CLAUDE.md, "Price")
        [[nodiscard]] Optional<ArtGenQuote> QuoteOfForm(const ArtGenPresetForm& form, int32_t runs, int32_t files, const ArtGenReference* sent) const;
        /// The same for runs of @p files files of jobs of @p set
        [[nodiscard]] Optional<ArtGenQuote> QuoteOfSet(const ArtGenSet& set, int32_t runs, int32_t files) const;
        /// What the provider @p name says it spent and may spend; null for a free one and while nobody says
        [[nodiscard]] const ArtGenSpend* SpendOf(StringView name) const;

        /// Queues a set (Sets/CLAUDE.md): validates like Request / RequestDraft, draws the shared seed when none is given, writes the manifest.
        /// The set's name, or why not. Jobs go out one per poll, first in first out
        std::expected<String, String> EnqueueSet(ArtGenSetRequest request);
        /// Starts the next Pending job whose provider is ready as the ordinary run when nothing else is in work. The poll and the end of a run
        /// call it; without a service the jobs wait
        void PumpSets();
        /// Cancels a Pending job at once, the running one through the service; any other job is left. NoSet for an unknown set or job
        ArtGenSetEdit CancelJob(StringView set, StringView job);
        /// Cancels every Pending job and the running one of @p set
        ArtGenSetEdit CancelSet(StringView set);
        /// Puts the Failed and Cancelled jobs of @p set (or only @p job) back to Pending, with nothing kept of the earlier try
        ArtGenSetEdit RetryJobs(StringView set, StringView job = {});
        /**
         * @brief Queues @p count more variants for every Done row of a set that is not active, on one fresh seed (@p seed when given), appended to
         * the variants the rows have (Sets/CLAUDE.md, "More variants"). @p jobs narrows the rows (empty: all). Kept, failed, cancelled and full rows
         * are left out and listed in the answer. Everything is checked first and a refusal changes nothing: `artgen_no_set`, `artgen_busy` (the set is
         * active), `invalid_params` (a bad count or seed, a seed that meets a variant of a row that would run, nothing to run)
         */
        std::expected<ArtGenMoreAnswer, ControlError> MoreVariants(StringView set, int32_t count, Optional<int64_t> seed = {}, const Vector<String>& jobs = {});
        /// Picks the variant @p seed of a job (saved in the manifest). On a **live** row (accepted, not kept) it switches: the variant is
        /// written into the game under the name the row was accepted as, and only then are the pick and the date changed; a failed write
        /// (also a row that another set replaced, FindNewerOwner) is `WriteFailed` and changes nothing. The row's own pick is written again
        /// only when the InstalledCheck says the game's file is another one, and never on a replaced row. A kept row takes no other pick
        /// (`NoVariant`). @p write gets what the write answered
        ArtGenSetEdit PickVariant(StringView set, StringView job, int64_t seed, ArtGenSwitch* write = nullptr);
        /// Accepts one image variant of a set row as the sprite @p sprite, through the acceptor of Accept (a drop of the variant, ArtGenDrag.h):
        /// the set's own processing (settings and frame, so a pawn stays smaller than a king), else the settings of its preset with a frame
        /// of its own; the set's atlas group. Only a write: the manifest, the pick and the row's `accepted` stay as they were, and no node is
        /// touched. The acceptor's answer, or `artgen_no_set`, `artgen_no_variant`, `artgen_accept_failed` (a sound variant, a bad name, a gone file)
        std::expected<ArtGenAcceptAnswer, ControlError> AcceptSetVariant(StringView set, StringView job, int64_t seed, StringView sprite);
        /// Accepts the candidate of every job of a finished set as its job's name, through the acceptors Accept uses, marking each row in the
        /// manifest (Sets/CLAUDE.md, "Accept all"): the pick, else for images the first variant. A kept row and a row another set replaced are skipped. The checks come first and a
        /// refusal by them changes nothing. With the batch hooks an image set's files are written first and the library is saved once; the
        /// rows are marked only after that save went through, so the manifest never names a row whose library entry was rolled back. A
        /// failure halfway leaves the rows before it accepted (and marked); a failed save marks none and says which files were written.
        /// A set with an atlas group and an installed AtlasPacker writes its rows into the group without packing it and packs it once after
        /// the last row, inside the batch, so nothing reaches TextureLibrary.xml before the batch's one save (the answer's `atlas`; a set of
        /// only kept or replaced rows packs nothing). A failed row or a failed pack leaves the rows done marked and in the game, says the
        /// group is not packed, and calling again finishes it
        std::expected<ArtGenAcceptSetAnswer, ControlError> AcceptSet(StringView name);
        /// Fixes the choice of every live row of a set, or of @p job only: the Keeper writes the kept seed into the game first, then the row is
        /// kept (its other variants leave the manifest) and the manifest written. A row the InstalledCheck finds replaced in the game fails as a
        /// failed Keeper does. Final; nothing live to keep is `invalid_params`, and so is a named row that another set replaced (the whole-set
        /// call skips such rows and lists them). The answer names the rows kept; a failure halfway names the row and the rows done
        std::expected<ArtGenKeepAnswer, ControlError> KeepSet(StringView name, StringView job = {});
        /// The other set that accepted a row under the same name and kind of @p job later, so the game's file is its variant now (null when
        /// @p job owns it, or was never accepted). A new accept's date is strictly later than the others' (`NewAcceptDate`), so a tie
        /// (the set later in the list is the newer) is left only for manifests written before that rule
        [[nodiscard]] const ArtGenSet* FindNewerOwner(const ArtGenSet& set, const ArtGenSetJob& job) const;
        [[nodiscard]] const ArtGenSet* FindSet(StringView name) const;
        [[nodiscard]] const Vector<ArtGenSet>& GetSets() const {
            return _sets;
        }
        /// Grows on every change the panel shows (a poll that changed the status, a step, an image, the end)
        [[nodiscard]] uint64_t Version() const {
            return _version;
        }
        [[nodiscard]] uint64_t PollCount() const {
            return _pollCount;
        }

        /// The handlers, public for the tests: each takes the params of the call and answers like the method. `HandlePoll` and `HandleSet` answer the
        /// compact text of the reply, written by hand: `request.preset` of the poll is a preset's name or an inline draft (two types under one key,
        /// the draft's text in the middle), and `artgen_set` is the manifest (`WriteArtGenSet`) with `state`
        std::expected<String, ControlError> HandlePoll(JsonView params);
        std::expected<ArtGenStaleAnswer, ControlError> HandleProgress(JsonView params);
        std::expected<ArtGenStaleAnswer, ControlError> HandleImage(JsonView params);
        std::expected<ArtGenStaleAnswer, ControlError> HandleDone(JsonView params);
        std::expected<ArtGenStaleAnswer, ControlError> HandleSpendReport(JsonView params);
        std::expected<ArtGenQueuedAnswer, ControlError> HandleGenerate(JsonView params);
        std::expected<ArtGenCancelAnswer, ControlError> HandleCancel(JsonView params);
        std::expected<ArtGenAcceptAnswer, ControlError> HandleAccept(JsonView params);
        std::expected<ArtInboxAnswer, ControlError> HandleInbox(JsonView params);
        std::expected<ArtGenStaleAnswer, ControlError> HandleSetupReport(JsonView params);
        std::expected<ArtGenSetupQueuedAnswer, ControlError> HandleSetup(JsonView params);
        std::expected<ArtGenSavedAnswer, ControlError> HandleSavePreset(JsonView params);
        /// `<app root>/artgen/presets/<name>.json`; empty without an app root
        [[nodiscard]] Path PresetFile(StringView name) const;
        /// The app preset that is @p name in other letters; none when one is named exactly @p name
        [[nodiscard]] Optional<String> FindAppPresetOfOtherCase(StringView name) const;
        std::expected<ArtGenEnqueueAnswer, ControlError> HandleEnqueue(JsonView params);
        std::expected<String, ControlError> HandleSet(JsonView params);
        std::expected<ArtGenPickAnswer, ControlError> HandlePick(JsonView params);
        std::expected<ArtGenRetryAnswer, ControlError> HandleRetry(JsonView params);
        std::expected<ArtGenAcceptSetAnswer, ControlError> HandleAcceptSet(JsonView params);
        std::expected<ArtGenKeepAnswer, ControlError> HandleKeep(JsonView params);
        std::expected<ArtGenMoreAnswer, ControlError> HandleMore(JsonView params);
        [[nodiscard]] ArtGenStateAnswer BuildState() const;
        std::expected<ArtGenSourcesAnswer, ControlError> HandleSources(JsonView params);
        /// Where art can be made, as `artgen_sources` and the panel Art Sources show it (Sources/CLAUDE.md)
        [[nodiscard]] ArtGenSourcesAnswer BuildSources() const;
        /// Makes the source @p id the default; why it cannot be, and then nothing changes
        std::expected<void, String> SetDefaultSource(StringView id);
        /// Asks the server of "My GPU machine" for its status and its list again; nothing waits
        void AskSources();

    private:
        /// The write of an accept of a variant, whoever holds it: the run or the inbox
        std::expected<ArtGenAcceptAnswer, ControlError> AcceptImageVariant(const ArtGenVariant& variant, StringView sprite, bool useOnSelected, const ArtGenImageSettings& settings,
                                                                           const String& atlas);
        std::expected<ArtGenAcceptAnswer, ControlError> AcceptSoundVariant(const ArtGenVariant& variant, const ArtGenSoundTarget& target, const ArtGenSoundSettings& settings, bool useOnSelected);
        std::expected<ArtGenAcceptAnswer, ControlError> AcceptModelVariant(const ArtGenVariant& variant, StringView name, bool useOnSelected);
        /// The write of AcceptSetVariant, on @p node too when given
        std::expected<ArtGenAcceptAnswer, ControlError> WriteSetVariant(StringView set, StringView job, int64_t seed, StringView sprite, SceneNode* node);
        /// The node "Use on selected" asks for: null when it was not asked, the refusal when none is selected
        [[nodiscard]] std::expected<SceneNode*, ControlError> NodeToUse(bool useOnSelected) const;
        void RegisterInboxControl(ControlService& service);
        void RegisterSourcesControl(ControlService& service);
        /// The source of a provider of the generation service, and the runs of this editor waiting or in work on it
        [[nodiscard]] ArtGenSourceAnswer ServiceSource(StringView id, StringView title) const;
        [[nodiscard]] int32_t QueueOnService(StringView provider) const;
        [[nodiscard]] ArtGenSourceAnswer GpuSource() const;
        [[nodiscard]] std::expected<ArtInboxFound, ControlError> FindInboxVariant(StringView order, int64_t seed);
        /// The run a report of the service is about, or null when it is about an older one (a late message after a new request)
        ArtGenRun* RunOf(JsonView params);
        /// The only way a variant enters the run, which holds one a seed (CLAUDE.md, "The contract"): it replaces one kept from an earlier run;
        /// false when this run already has one of the seed, and the first stands
        bool AddRunVariant(ArtGenVariant variant);
        std::expected<uint32_t, String> Queue(StringView preset, String presetData, StringView subject, int32_t count, Optional<int64_t> seed, bool keepVariants, Optional<ArtGenReference> reference,
                                              Optional<double> maxCost, Optional<ArtGenTarget> target);
        /// @p asked, else the chosen target for a comfyui preset and the service for any other; why @p asked cannot be
        [[nodiscard]] std::expected<ArtGenTarget, String> TargetFor(Optional<ArtGenTarget> asked, StringView provider) const;
        /// Turns the client to the project of the app root and takes up its order, once no run is in work
        void BindGpuProject();
        /// The order found with the project becomes the run again, or the run of its set's job
        void ReattachGpuOrder();
        /// Writes and submits the order of @p run; @p more marks a job's run for further variants
        std::expected<void, String> SubmitGpuRun(const ArtGenRun& run, bool more);
        /// Fails the Running run and setup action of the service that the poll of @p instance, holding @p heldRun and @p heldSetup, shows to be lost
        void EndLostActions(StringView instance, Optional<int64_t> heldRun, Optional<int64_t> heldSetup);
        /// Takes what moved in the order into the run, ends the run with it
        void SyncGpuRun();
        void TakeGpuVariant(const ArtGenVariant& variant);
        void RefreshGpuRow();
        /// With no service connected, the form lists the presets and workflows of the files (ArtGenGpuCatalog)
        void ReadGpuCatalog();
        /// What a control call or a queued job left for TickGpu() is done in the next frame
        void AskGpuFrame() const;
        void ReadCatalog(JsonView params);
        void ReadProviders(JsonView params);
        /// The quote of a request of the preset @p saved by name, or of a draft (null) on @p provider; @p facts are the sent content's
        [[nodiscard]] Optional<ArtGenQuote> Quote(const ArtGenPreset* saved, ArtGenPriceFacts facts, StringView provider, int32_t runs, int32_t files, const ArtGenReference* sent) const;
        [[nodiscard]] ArtGenSet* MutableSet(StringView name);
        /// The job of `_run` while it is Running (the run is the work of a set), else null
        [[nodiscard]] ArtGenSetJob* RunningJobOfRun(ArtGenSet*& set);
        /// The `accepted.date` of an accept of @p name by @p set now: strictly later than the date of every row of the other sets of its kind
        /// that holds the name (live or kept), so `FindNewerOwner` never meets a tie of two accepts within one second
        [[nodiscard]] String NewAcceptDate(const ArtGenSet& set, StringView name) const;
        /// Whether the InstalledCheck says the game's file of the row is not its pick; a row or a variant with nothing to compare is not
        [[nodiscard]] bool IsAnotherFileInApp(const ArtGenSet& set, const ArtGenSetJob& job) const;
        /// Writes the manifest. A failure is kept in `set.unsaved`, which RetryUnsavedSets() works off
        void SaveSet(ArtGenSet& set);
        /// The `unsaved` member of an answer about the set @p name: why its manifest is not written; none when it is, or there is no such set
        [[nodiscard]] Optional<String> UnsavedOf(StringView name) const;
        /// An error has no `unsaved` member: a call that failed halfway says it in the message
        void AppendUnsaved(ControlError& error, StringView name) const;
        /// The row's pick is @p seed now, so the inbox shows and sends no other
        void NoteInboxPick(StringView set, StringView job, int64_t seed);
        /// The document of a preset: a draft's @p presetData, else the text of the saved one by @p preset (empty when unknown)
        [[nodiscard]] StringView PresetTextOf(StringView presetData, StringView preset) const;
        /// The image settings a preset (a draft's @p presetData, else the saved one by @p preset) asks for; a malformed `accept` is the defaults
        [[nodiscard]] ArtGenImageSettings ImageSettingsOf(StringView presetData, StringView preset) const;
        /// The `atlas` group a preset (a draft's @p presetData, else the saved one by @p preset) names; empty when none, or when the value is not a valid name
        [[nodiscard]] String AtlasOf(StringView presetData, StringView preset) const;
        /// What the rows of an image set are written with: the set's own processing, else (the first Accept all) one measured now over every
        /// variant of every Done job; none (the identity plan) for a legacy set or settings that change nothing. Nothing is stored here
        [[nodiscard]] std::expected<Optional<ArtGenSetProcessing>, String> ProcessingOfSet(const ArtGenSet& set, const Path& root) const;
        /// What a preset of this content makes as far as the polls tell: its workflow's kind, without a workflow the one kind of its provider; empty
        /// when they do not tell
        [[nodiscard]] String KindOfContent(JsonView preset) const;
        /// The kind of the set's preset (the catalog's) or of its draft's content; the set's own kind while the polls do not tell it
        [[nodiscard]] String KindOfSet(const ArtGenSet& set) const;
        /// The acceptor of @p kind is installed
        [[nodiscard]] bool CanWriteKind(StringView kind) const;
        /// A variant of a set written into the game as @p name by the acceptor of its kind (a sound with the default settings, no node); only
        /// an image takes @p plan
        std::expected<ArtGenAcceptAnswer, ControlError> WriteRow(const ArtGenVariant& variant, StringView name, const ArtGenImagePlan& plan) const;
        /// False when the job failed at once (an order that cannot be written), so the queue goes on
        bool StartJob(ArtGenSet& set, ArtGenSetJob& job);
        [[nodiscard]] bool CanTellProviderOf(const ArtGenSet& set) const;
        /// @p set has a provider that can be told, and the polling service says it is not ready
        [[nodiscard]] bool WaitsForProvider(const ArtGenSet& set) const;
        /// The run just ended: the job it was the work of takes its state (Done, Failed, Cancelled with @p cancelReason) and the manifest is written
        void EndSetJob(StringView cancelReason);
        void RecordSetImage(const ArtGenVariant& variant);
        void QueueSet(StringView name);
        /// The methods of the sets (ArtGenSessionSets.cpp): the handlers and their descriptions
        void RegisterSetControl(ControlService& service);
        /// `artgen_cancel` with `job` or `set`: the one job, or the whole set
        std::expected<ArtGenCancelAnswer, ControlError> CancelFromParams(JsonView params);
        [[nodiscard]] Vector<ArtGenSetSummaryAnswer> BuildSetSummaries() const;

        Clock _clock;
        Acceptor _acceptor = nullptr;
        SoundAcceptor _soundAcceptor = nullptr;
        ModelAcceptor _modelAcceptor = nullptr;
        Keeper _keeper = nullptr;
        InstalledCheck _installedCheck = nullptr;
        FrameMeasurer _frameMeasurer = nullptr;
        AtlasPacker _atlasPacker = nullptr;
        BatchBegin _batchBegin = nullptr;
        BatchEnd _batchEnd = nullptr;
        IntrusivePtr<SceneNode> _selectedNode;
        String _appRoot;
        Vector<ArtGenSet> _sets;
        Vector<String> _setQueue;  // the sets with work, in the order they were queued or retried: the next job comes from the first
        ArtGenServiceStatus _status;
        ArtGenRun _run;
        ArtGenRun _lastSingleRun;  // moved here when a set's job takes `_run`, so a job that follows the single run still reads its end
        Optional<ArtGenReference> _referenceSlot;
        ArtInbox _inbox;
        UniquePtr<ArtInboxServer> _inboxServer;  // none before EnableArtInboxServer()
        uint32_t _inboxRunId = 0;                // the run the inbox was last scanned for, and whether it had ended
        bool _inboxRunEnded = false;
        ArtGenSetup _setup;
        uint32_t _nextId = 1;
        uint64_t _nextRevision = 1;
        bool _stopService = false;
        bool _refreshCatalog = false;  // a preset was saved: the next poll asks the service to look at the files again
        String _catalogPresets;        // the raw text of the two lists of the last poll, so an unchanged list is not read again
        String _catalogWorkflows;
        String _catalogProviders = "[]";  // the same for the list of providers; an absent list reads as this
        double _lastPollSeconds = -1.0;
        uint64_t _pollCount = 0;
        uint64_t _version = 0;
        ControlService* _registeredOn = nullptr;  // also where an accept reports the node it wrote
        UniquePtr<ArtGenSessionGpu> _gpu;         // none before EnableGpu()
        Optional<ArtGenTarget> _chosenTarget;
        bool _localService = true;
        Optional<std::chrono::steady_clock::time_point> _manifestRetry;
    };

}  // namespace BECore
