#pragma once

#include <BECore/Audio/AudioClip.h>
#include <BECore/Audio/AudioTypes.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Renderer/ITexture.h>
#include <BECore/Resource/ResourceHandle.h>
#include <BECore/Types/Types.h>
#include <Events/SubscriptionHolder.h>
#include <Widgets/ArtGen/ArtGenSession.h>
#include <Widgets/ArtGen/Gpu/ArtGenGpuTransport.h>
#include <Widgets/ArtGen/Inbox/ArtInboxPanelSlots.h>
#include <Widgets/ArtGen/Model3D/ArtGenModelView.h>
#include <Widgets/PanelAssets/IPanelModel.h>
#include <cstdint>

namespace BECore {

    namespace RenderEvents {
        struct NewFrameEvent;
    }

    /// The arguments the buttons of `ArtInboxPanel.xml` give are the ids of rows
    struct ArtInboxOrderView {
        BE_CLASS(ArtInboxOrderView)

        BE_REFLECT_FIELD String id;
        BE_REFLECT_FIELD bool selected = false;
        BE_REFLECT_FIELD String newMark;
        BE_REFLECT_FIELD String subject;
        BE_REFLECT_FIELD String source;
        BE_REFLECT_FIELD String date;
        BE_REFLECT_FIELD String kind;
        BE_REFLECT_FIELD uint64_t count = 0;
        BE_REFLECT_FIELD String madeFor;
    };

    struct ArtInboxRemoteView {
        BE_CLASS(ArtInboxRemoteView)

        BE_REFLECT_FIELD String id;
        BE_REFLECT_FIELD String madeFor;
        BE_REFLECT_FIELD String state;
        BE_REFLECT_FIELD bool canGet = false;
    };

    /// The picked order and its picked variant
    struct ArtInboxPickedView {
        BE_CLASS(ArtInboxPickedView)

        BE_REFLECT_FIELD bool has = false;
        BE_REFLECT_FIELD String title;
        BE_REFLECT_FIELD String details;
        BE_REFLECT_FIELD bool canChoose = false;
        BE_REFLECT_FIELD bool canReject = false;
        BE_REFLECT_FIELD bool canUnmark = false;
        BE_REFLECT_FIELD bool isSound = false;
        BE_REFLECT_FIELD bool canListen = false;
        BE_REFLECT_FIELD bool playing = false;
        BE_REFLECT_FIELD String name;  // what Accept writes the variant as; typed by the person
        BE_REFLECT_FIELD bool useOnSelected = false;
        BE_REFLECT_FIELD bool haveNode = false;
        BE_REFLECT_FIELD String useOnSelectedTip;
        BE_REFLECT_FIELD bool canAccept = false;
        BE_REFLECT_FIELD String madeFor;
        BE_REFLECT_FIELD String message;
        BE_REFLECT_FIELD bool failed = false;
        BE_REFLECT_FIELD String unsaved;  // why the manifest of a row's set is behind; goes by itself once it is written
    };

    /// What `ArtInboxPanel.xml` binds to, as `inbox.<field>`
    struct ArtInboxPanelView {
        BE_CLASS(ArtInboxPanelView)

        BE_REFLECT_FIELD bool empty = true;
        BE_REFLECT_FIELD String notice;
        BE_REFLECT_FIELD String countText;
        BE_REFLECT_FIELD Vector<ArtInboxOrderView> orders;
        BE_REFLECT_FIELD Vector<ArtInboxRemoteView> remote;
        BE_REFLECT_FIELD ArtInboxPickedView picked;
    };

    /// A variant of the picked order as the slot draws it
    struct ArtInboxTile {
        int64_t seed = 0;
        String path;
        uint64_t fileSize = 0;  // what `path` held when it was loaded (ArtInboxVariant)
        int64_t fileTimeNs = 0;
        String kind;
        bool chosen = false;
        bool rejected = false;
        ResourceHandle<ITexture> texture;  // of an image
        ResourceHandle<AudioClip> clip;    // of a sound
        Vector<float> waveform;            // of the loaded clip
        float seconds = 0.0f;
        bool measured = false;
    };

    /// What a test hands the model in place of the editor's own
    struct ArtInboxPanelServices {
        /// Null: the editor's session, whose server reader the model then enables
        ArtGenSession* session = nullptr;
        /// The server reader's transport and the folder of the sign-in, for a session that was handed in; null: no reader
        UniquePtr<IArtGenGpuTransport> transport;
        String userDirectory;
    };

    /**
     * @brief The model of the Art Inbox panel (`config/panels/ArtInboxPanel.xml`), with no ImGui: what has arrived, the picked order and what the
     * person does with it (Inbox/CLAUDE.md, "The panel")
     */
    class ArtInboxPanelModel : public IPanelModel, public SubscriptionHolder {
        BE_CLASS(ArtInboxPanelModel)
    public:
        ArtInboxPanelModel();
        ~ArtInboxPanelModel() override;

        /// Before `Initialize` (a test)
        void SetServices(ArtInboxPanelServices services);

        void Initialize() override;
        [[nodiscard]] TypedRef GetObject() override;
        void Update() override;
        void EndUpdate() override;
        void OnOpenChanged(bool open) override;
        bool RunCommand(StringView id, StringView argument) override;

        [[nodiscard]] const ArtInboxPanelView& GetView() const {
            return _view;
        }

        [[nodiscard]] ArtGenSession& GetSession() const;

        /// The variants of the picked order
        [[nodiscard]] const Vector<ArtInboxTile>& GetTiles() const {
            return _tiles;
        }

        [[nodiscard]] const Optional<int64_t>& GetSelectedSeed() const {
            return _seed;
        }

        /// The seed of the sound that plays; none when nothing does
        [[nodiscard]] const Optional<int64_t>& GetPlayingSeed() const {
            return _playingSeed;
        }

        /// The preview of the picked model
        [[nodiscard]] ArtGenModelView& GetModelView() {
            return _modelView;
        }

        /// The slot's click, applied in `EndUpdate`
        void NotePick(int64_t seed) {
            _pickedSeed = seed;
        }

    private:
        /// Takes the server's replies and starts what is due, the panel open or not
        void OnNewFrame(const RenderEvents::NewFrameEvent& event);
        void Select(StringView order);
        void Mark(Optional<int64_t> seed, ArtInboxChoice choice);
        void SetMessage(String message, bool failed);
        /// The view and the tiles from the inbox, the server's reader and the selection
        void Refresh();
        void RefreshPicked();
        void SyncTiles(const ArtInboxOrder& order);
        void DropTiles();
        /// Waveforms of the clips that have loaded since the last frame, the picked model's preview and what Accept and Play may do now
        void UpdatePicked();
        void Listen();
        void Accept();
        void StopSound();

        ArtInboxPanelView _view;
        ArtInboxPanelServices _services;
        ArtInboxPanelSlots _slots{*this};

        String _selected;  // the id of the picked order; empty: none
        Optional<int64_t> _seed;
        Optional<int64_t> _pickedSeed;
        String _pickedSet;  // of a picked row of a set; empty otherwise
        String _unsaved;    // the `ArtGenSet::unsaved` of it the view shows
        Vector<ArtInboxTile> _tiles;
        ArtGenModelView _modelView;
        AudioHandle _playing;
        Optional<int64_t> _playingSeed;

        // The keys of the last refresh
        bool _stale = true;
        uint64_t _inboxVersion = 0;
        uint32_t _serverVersion = 0;
    };

}  // namespace BECore
