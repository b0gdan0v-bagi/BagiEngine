#pragma once

#include <BECore/Audio/AudioClip.h>
#include <BECore/Audio/AudioTypes.h>
#include <BECore/Clipboard/ClipboardTypes.h>
#include <BECore/Control/ControlJobs.h>
#include <BECore/Control/ControlTypes.h>
#include <BECore/RefCounted/RefCounted.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Renderer/ITexture.h>
#include <BECore/Resource/ResourceHandle.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/MoveOnlyFunction.h>
#include <BECore/Widgets/EditorDocuments.h>
#include <BECore/Widgets/PanelAssets/PanelElements.h>
#include <Events/SubscriptionHolder.h>
#include <Widgets/ArtGen/ArtGenJobKinds.h>
#include <Widgets/ArtGen/ArtGenPanelSlots.h>
#include <Widgets/ArtGen/ArtGenPanelViews.h>
#include <Widgets/ArtGen/ArtGenPresetForm.h>
#include <Widgets/ArtGen/ArtGenSession.h>
#include <Widgets/ArtGen/ArtGenSound.h>
#include <Widgets/ArtGen/ArtGenVerdict.h>
#include <Widgets/ArtGen/Model3D/ArtGenModelSlot.h>
#include <Widgets/ArtGen/Reference/ArtGenReferencePanel.h>
#include <Widgets/ArtGen/Sets/ArtGenSetPanel.h>
#include <Widgets/Feedback/EditorProgress.h>
#include <Widgets/PanelAssets/IPanelModel.h>
#include <cstdint>
#include <expected>

namespace BECore {

    class ControlService;
    struct ArtGenVariantDropEvent;
    struct SceneSelectionChangedEvent;
    namespace RenderEvents {
        struct NewFrameEvent;
    }

    /// The literal `argument`s of the `artgen.*` buttons (EditorCommands.h); any other text does nothing
    namespace ArtGenPanelArgs {
        inline constexpr StringView kStart = "start";
        inline constexpr StringView kDisconnect = "disconnect";
        inline constexpr StringView kPlan = "plan";
        inline constexpr StringView kInstall = "install";
        inline constexpr StringView kStop = "stop";
        inline constexpr StringView kCancel = "cancel";
        inline constexpr StringView kDismiss = "dismiss";
        inline constexpr StringView kNew = "new";
        inline constexpr StringView kDuplicate = "duplicate";
        inline constexpr StringView kSave = "save";
        inline constexpr StringView kSaveAs = "saveAs";
        inline constexpr StringView kRevert = "revert";
        inline constexpr StringView kResetSize = "resetSize";
        inline constexpr StringView kAcceptDefaults = "acceptDefaults";
        inline constexpr StringView kTakeSlot = "takeSlot";
        inline constexpr StringView kRemoveReference = "removeReference";
        inline constexpr StringView kUseFile = "useFile";
        inline constexpr StringView kClear = "clear";
        inline constexpr StringView kUseSprite = "useSprite";
        inline constexpr StringView kUseShape = "useShape";
        inline constexpr StringView kGenerate = "generate";
        inline constexpr StringView kImage = "image";
        inline constexpr StringView kSound = "sound";
        inline constexpr StringView kModel = "model";
    }  // namespace ArtGenPanelArgs

    /// What the model talks to. The editor keeps every default; a test replaces them before `Initialize`
    struct ArtGenPanelServices {
        ArtGenSession* session = nullptr;                       ///< null: ArtGenSession::GetInstance()
        ControlService* control = nullptr;                      ///< null: CoreManager's; the session registers its methods on it
        MoveOnlyFunction<ControlServerStatus()> controlStatus;  ///< empty: the control service's status
        MoveOnlyFunction<double()> clock;                       ///< monotonic seconds; empty: the steady clock
        /// Starts the bridge for the control API on @p port; false with @p error. Empty: the engine checkout's bridge (ArtGenLaunch.h)
        MoveOnlyFunction<bool(uint16_t port, String& error)> launchBridge;
        /// Asks the application to turn the control API on. Empty: ApplicationEvents::StartControlServerRequestEvent
        MoveOnlyFunction<void()> startControl;
        /// Reads the text clipboard for Paste token; the callback comes later, as the Clipboard's does. Empty: CoreManager's clipboard
        MoveOnlyFunction<void(ClipboardCallback)> readClipboard;
    };

    /// A Paste token that waits for the clipboard. Its own object: the read cannot be withdrawn and may answer after the model is gone
    struct ArtGenTokenPaste : public RefCounted {
        /// The address field as it was at the press
        String address;
        Optional<ClipboardText> text;
    };

    /**
     * @brief The model of the Generate panel (`config/panels/GeneratePanel.xml`), with no ImGui
     *
     * Made with its `AssetPanelWidget` whether the window is open or not, so the control methods, the acceptors, the job kinds (`ArtGenJobKinds.h`) and the answer to a
     * variant dragged into another panel exist from the editor's start. The state of a run lives in `ArtGenSession`, which outlives the panel.
     *
     * `Update` first applies what the controls wrote into the view (a field that differs from the form, an index that differs from the one shown; a pick of a preset
     * drops the edits), loads the first preset that loads, or a new one, while the form is empty, and makes the view again only when a key moved (the form's revision, the session's `Version()`,
     * whether a service polls, the control API's status, the bridge it started and the end of its start window), so a steady `Update` allocates nothing. A slot (`ArtGenPanelSlots`) notes a click and
     * `EndUpdate` applies it. One sound plays at a time. The Set tab gives its pictures and sound back after a frame that did not draw it, a close of the panel
     * included; the model's death stops the sound and drops every picture and clip it loaded.
     *
     * Commands: `EditorCommandIds::kArtGen*`, run only while the panel is open. The rest: CLAUDE.md here, Provider/CLAUDE.md and Gpu/CLAUDE.md.
     */
    class ArtGenPanelModel : public IPanelModel, public SubscriptionHolder {
        BE_CLASS(ArtGenPanelModel)
    public:
        /// Seconds a started bridge gets to make its first poll before the line says it did not come
        static constexpr double kBridgeStartSeconds = 15.0;
        /// Seconds between two questions about "My GPU machine" while its line is on screen
        static constexpr double kGpuStatusSeconds = 30.0;

        ArtGenPanelModel();
        ~ArtGenPanelModel() override;

        /// Replaces what the model talks to; before `Initialize` (a test)
        void SetServices(ArtGenPanelServices services);

        void Initialize() override;
        [[nodiscard]] TypedRef GetObject() override;
        void Update() override;
        void EndUpdate() override;
        void OnOpenChanged(bool open) override;
        bool RunCommand(StringView id, StringView argument) override;

        [[nodiscard]] const ArtGenPanelView& GetView() const {
            return _view;
        }

        [[nodiscard]] ArtGenPanelView& GetMutableView() {
            return _view;
        }

        [[nodiscard]] ArtGenSession& GetSession() const;

        /// The setup action or the run the service works on now, if any: the progress source `Initialize` registers, which holds while the panel is closed
        [[nodiscard]] Optional<EditorProgress> ReadProgress();

        /// The preset being edited. A slot may edit it in place: the view follows in the next `Update`
        [[nodiscard]] ArtGenPresetForm& GetForm() {
            return _form;
        }

        /// The variants slot's clicks, applied in `EndUpdate`: a tile picks its variant (and fills an empty name from the subject), the dice puts its
        /// seed into the run form, Use as reference fills the session's slot with the picked picture
        void NotePick(int64_t seed) {
            _pickedSeed = seed;
        }

        void NoteDice(int64_t seed) {
            _diceSeed = seed;
        }

        void NoteUseAsReference(int64_t seed) {
            _referenceSeed = seed;
        }

        /// The sounds slot's Play of the row @p row (an index of the run's variants), or Stop with -1; applied in `EndUpdate`
        void NotePlayRow(int32_t row) {
            _playRow = row;
        }

        /// The row that plays now: an index of the run's variants, `kPreviewRow` or `kSetTabRow`; -1 when nothing does
        [[nodiscard]] int32_t GetPlayingRow() const {
            return _playingRow;
        }

        /// The Set tab's player: one sound plays at a time, so a row's or the preview's stops
        void PlaySetTabSound(const AudioClip& clip) {
            PlaySound(clip, kSetTabRow);
        }

        void StopSound();

        static constexpr int32_t kPreviewRow = -2;
        static constexpr int32_t kSetTabRow = -3;

        /// The variant the Accept section works on
        [[nodiscard]] const Optional<int64_t>& GetSelectedSeed() const {
            return _selectedSeed;
        }

        [[nodiscard]] ArtGenModelSlot& GetModelSlot() {
            return _models;
        }

    private:
        friend class ArtGenPanelSlots;

        [[nodiscard]] ControlServerStatus ControlStatus();
        /// Monotonic seconds of the services' clock
        [[nodiscard]] double Now();
        /// Whether what the form generates goes to "My GPU machine"
        [[nodiscard]] bool RunsOnGpu() const;
        void RefreshGpu();
        /// Asks about the machine again when the last answer is old
        void KeepGpuStatusFresh();
        /// Applies a pick of the Provider combo: a provider of the service, or "My GPU machine"
        void PickProvider(int32_t row);
        void PasteGpuToken();
        /// Signs in once the clipboard has answered
        void TakePastedToken();
        void SignOutGpu();
        void OnSelectionChanged(const SceneSelectionChangedEvent& event);
        /// Moves the order on "My GPU machine", the panel open or not
        void OnNewFrame(const RenderEvents::NewFrameEvent& event);
        void RunService(StringView argument);
        void RunSetup(StringView argument);
        void StartBridge(uint16_t port);
        [[nodiscard]] bool IsStarting();
        void RefreshService(const ControlServerStatus& control, bool starting);
        void RefreshSetup();

        void InitPresetRows();
        void RunPreset(StringView argument);
        /// The Save-as dropdown opened: its name starts as the form's
        void OpenSaveAs();
        /// @p personAsked: a Save of the panel, whose second click may replace another preset; a save of everything never does
        void SaveForm(StringView name, bool personAsked);
        void AppendDocuments(Vector<EditorDocumentState>& out) const;
        /// Numbers the form's name (`_2`, `_3`, ...) until no preset has it, so that a new or copied preset is saved over none
        void TakeFreeName();
        void SetFormMessage(String message, bool isError);
        /// The view's edits into the form, before the view is made again
        void ApplyPresetEdits();
        void ApplyPresetRefEdits();
        /// The first preset that loads, else a new one on the first workflow, once the service has said what there is
        void LoadFirstPreset();
        void RefreshPreset();
        void RefreshPresetRef();
        void RefreshWorkflowRows(const ArtGenWorkflow* current);
        void RefreshProviderRows();
        /// The size fields or the size list of the preset view
        void RefreshSize(const ArtGenProvider* provider, const ArtGenWorkflow* workflow);
        /// The modes of a Reference section the form's provider lacks are off
        void RefreshModeRows(Vector<ArtGenComboRow>& rows) const;

        /// The service's description of the form's provider, or null
        [[nodiscard]] const ArtGenProvider* FormProvider() const;
        /// The form's workflow as the service describes it, or null (also for a provider without workflows)
        [[nodiscard]] const ArtGenWorkflow* FormWorkflow() const;
        /// The inputs the form's Settings come from: the workflow's, or those of a provider without workflows; null while neither is described
        [[nodiscard]] const Vector<ArtGenWorkflowInput>* FormInputs() const;
        [[nodiscard]] bool FormTakesWeight() const;

        void InitRunRows();
        /// The reference slot is the session's: Use as reference fills it from anywhere, the next Generate sends it
        void RunReference(StringView argument);
        void ApplyRefEdits();
        void RefreshRef();
        void RunRun(StringView argument);
        /// The form of the run every frame (its checks read the typed subject), the run's texts when the session moved
        void UpdateRun(bool sessionMoved);
        void RefreshRunTexts();
        void RefreshRunCost();
        /// The price view of the next Generate, every frame without a string built
        void UpdatePrice();
        [[nodiscard]] bool IsGenerateGated() const;
        /// Generate has something to make from: a subject, or for a model preset the picture in the slot
        [[nodiscard]] bool HasRunInput() const;
        /// `image`, `audio` or `model` (ArtGenSet's kinds): the workflow's, or the only one of a provider without workflows
        [[nodiscard]] StringView PresetKind() const;
        [[nodiscard]] bool PresetMakesImages() const;
        void UpdateAccept();
        void RunAccept(StringView argument);
        /// A panel dropped a dragged variant (ArtGenDrag.h): accepts it as the sprite the event names and answers in the event's result
        void OnVariantDropped(const ArtGenVariantDropEvent& event);
        /// Takes the answer of an image Accept (the button's or a drop's) into the message line and the sprite Use as reference takes
        void NoteImageAccepted(StringView sprite, const std::expected<ArtGenAcceptAnswer, ControlError>& result);
        /// Reads the picked image's drawn box when the pick changes and makes the summary line again when that or a setting changed
        void RefreshAcceptSummary(const ArtGenVariant& variant);
        /// Fills the name field from the subject of the run while it is empty or still holds what the panel put there
        void FollowSubject();
        /// Makes the notice of what Accept would replace again when the name, the kind of the picked @p variant (null: none), the session, the
        /// sprite library or an accept moved
        void RefreshReplaceNotice(const ArtGenVariant* variant);
        void SyncThumbnails(const ArtGenRun& run);
        void DropThumbnails();
        /// The clicks the variants and sounds slots noted while they drew
        void ApplyNotedClicks();

        void InitSoundRows();
        /// The view's sound settings into the model's, before the view is made again
        void ApplySoundEdits();
        void RefreshSoundView();
        void UpdateSoundAccept();
        void RunListen();
        void AcceptSound();
        void AcceptModel();
        void PlaySound(const AudioClip& clip, int32_t row);
        /// Forgets a sound that ended by itself
        void RefreshPlaying();
        /// The Set tab is not on screen: stops its sound and gives its pictures back
        void ReleaseSetTab();
        void SyncSounds(const ArtGenRun& run);
        void DropSounds();
        /// The loaded clip of the picked sound; null when none is picked, it is not a sound or it has not loaded
        [[nodiscard]] const AudioClip* PickedClip() const;

        ArtGenPanelView _view;
        ArtGenPanelServices _services;

        // The bridge this panel started: when (the services' clock), so the line says "starting" until it polls; why it could not start
        double _bridgeStartedAt = -1.0;
        bool _bridgeWaitsForControl = false;  // Start the service turned the control API on: the bridge starts once it listens
        String _bridgeError;
        String _setupError;
        String _serviceProvider;  // the provider the service view was made for

        // The preset being edited: loaded from the service's list, a new one, or a copy; Generate sends it inline while it is unsaved
        ArtGenPresetForm _form;
        String _formMessage;
        bool _formMessageIsError = false;
        /// The app preset a Save was held back from, and the form's revision then: the same Save again replaces it
        String _replaceName;
        uint64_t _replaceRevision = 0;
        ArtGenPanelSlots _slots{*this};
        EditorProgressHandle _progressSource;
        EditorDocumentsHandle _documents;
        ArtGenRunJobKind _runJobKind{*this};
        ArtGenSetupJobKind _setupJobKind{*this};
        // After the kinds: a registration ends before the kind it names
        ControlJobKindHandle _runJobHandle;
        ControlJobKindHandle _setupJobHandle;
        // What the preset view showed of a value the form does not hold as shown: an edit is a view value that differs from these
        int32_t _shownIndex = -1;
        int32_t _shownWorkflowIndex = -1;
        int32_t _shownProviderIndex = -1;
        int32_t _shownSizeIndex = -1;
        int32_t _shownWidth = 0;
        int32_t _shownHeight = 0;
        int32_t _shownMaxSizeIndex = -1;
        int32_t _shownRefModeIndex = -1;
        float _shownRefWeight = 0.0f;
        // The rows of the Provider combo beyond the service's own; -1 while there is none
        int32_t _comfyRow = -1;
        int32_t _gpuRow = -1;
        IntrusivePtr<ArtGenTokenPaste> _paste;
        String _gpuAddressSeen;  // the address signed in to that the field was last filled from
        String _signInError;
        Optional<double> _gpuAskedAt;
        Vector<String> _workflowOfRow;  // the name of the workflow of each row of `workflows`
        uint64_t _presetVersion = 0;
        uint64_t _formRevision = 0;
        bool _presetStale = true;

        ArtGenReferencePanel _referencePanel;
        Optional<ArtGenReference> _refShown;  // the slot the ref view was made from: an edit applies only over it
        String _typedPathSeen;
        uint64_t _runVersion = 0;
        bool _runStale = true;
        String _requestError;

        // One thumbnail per variant of the run, in its order; a path that leaves the run is evicted
        Vector<ResourceHandle<ITexture>> _thumbnails;
        Vector<String> _thumbnailPaths;
        Vector<uint64_t> _thumbnailRevisions;
        Vector<ArtGenVerdict> _verdicts;
        ArtGenModelSlot _models;
        Optional<int64_t> _selectedSeed;
        // Noted by the variants slot while it drew, applied in EndUpdate
        Optional<int64_t> _pickedSeed;
        Optional<int64_t> _diceSeed;
        Optional<int64_t> _referenceSeed;

        /// One sound variant: its clip (loaded from the FLAC the service wrote), and once loaded its waveform and numbers
        struct SoundRow {
            String path;
            uint64_t revision = 0;
            ResourceHandle<AudioClip> clip;
            Vector<float> waveform;
            ArtGenSoundStats stats;
            bool measured = false;
        };
        Vector<SoundRow> _sounds;
        AudioHandle _playing;
        int32_t _playingRow = -1;
        Optional<int32_t> _playRow;        // noted by the sounds slot
        IntrusivePtr<AudioClip> _preview;  // the picked sound as Accept would write it
        String _previewError;
        ArtGenSoundSettings _soundSettings;
        bool _soundStale = true;
        bool _soundAcceptStale = true;
        bool _tipReplaceClip = false;  // what the Accept tip of a sound was made for
        String _tipClipPath;
        ArtGenSetPanel _setPanel;
        bool _setTabDrawn = false;

        String _acceptMessage;
        bool _acceptFailed = false;
        String _acceptedSprite;  // the sprite the last successful Accept wrote: Use as reference takes it
        bool _acceptStale = true;
        StringView _nodeRefusal;  // why the selected node takes no component; a literal of HierarchyModel
        Optional<int64_t> _acceptShownSeed;
        String _autoName;         // what the panel last put into the name field itself
        uint32_t _nameRunId = 0;  // the run the field last followed
        // What the notice of a replacement was made of: the app is looked at again only when one of them moved
        String _noticeName;
        String _noticeKind;
        uint64_t _noticeVersion = 0;
        uint32_t _noticeRevision = 0;
        bool _noticeStale = true;

        // What Accept would make of the picked image. The file is decoded once per pick (a slider drag must not decode it per frame), the line is made
        // again only when the box or a setting changes
        uint64_t _boundsRevision = 0;  // of the variant that was read; 0: none yet
        Optional<ArtGenIntRect> _drawn;
        int32_t _imageWidth = 0;
        int32_t _imageHeight = 0;
        ArtGenImageSettings _summarySettings;
        bool _summaryValid = false;

        // The keys of the last refresh: the view is made again only when one moved or the model changed what it shows
        bool _stale = true;
        uint64_t _version = 0;
        ControlServerStatus _control;
        bool _connected = false;
        bool _starting = false;
    };

}  // namespace BECore
