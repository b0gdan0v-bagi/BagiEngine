#pragma once

#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Types/Types.h>
#include <Widgets/ArtGen/ArtGenSession.h>
#include <Widgets/PanelAssets/IPanelModel.h>
#include <chrono>
#include <cstdint>

namespace BECore {

    /// One source in words; the argument of the row's button is its id
    struct ArtSourceRowView {
        BE_CLASS(ArtSourceRowView)

        BE_REFLECT_FIELD String id;
        BE_REFLECT_FIELD String name;
        BE_REFLECT_FIELD String state;
        BE_REFLECT_FIELD String style;  // a PanelTextStyle of the state
        BE_REFLECT_FIELD String reason;
        BE_REFLECT_FIELD String kinds;
        BE_REFLECT_FIELD String queue;
        BE_REFLECT_FIELD String mark;  // says which row is the default
        BE_REFLECT_FIELD String useText;
        BE_REFLECT_FIELD bool canUse = false;
    };

    /// What `ArtSourcesPanel.xml` binds to, as `sources.<field>`
    struct ArtSourcesPanelView {
        BE_CLASS(ArtSourcesPanelView)

        BE_REFLECT_FIELD Vector<ArtSourceRowView> rows;
        BE_REFLECT_FIELD String warning;  // of a default that is not ready
        BE_REFLECT_FIELD bool hasWarning = false;
    };

    /**
     * @brief The model of the Art Sources panel (`config/panels/ArtSourcesPanel.xml`), with no ImGui: the session's sources in words, and the
     * pick of the default (CLAUDE.md here, "The panel")
     */
    class ArtSourcesPanelModel : public IPanelModel {
        BE_CLASS(ArtSourcesPanelModel)
    public:
        ArtSourcesPanelModel() = default;

        /// Before `Initialize`: a test's session in place of the editor's
        void SetSession(ArtGenSession* session) {
            _session = session;
        }

        [[nodiscard]] TypedRef GetObject() override;
        void Update() override;
        void OnOpenChanged(bool open) override;
        bool RunCommand(StringView id, StringView argument) override;

        [[nodiscard]] const ArtSourcesPanelView& GetView() const {
            return _view;
        }

    private:
        [[nodiscard]] ArtGenSession& GetSession() const;
        void Ask();
        /// Asks on a period while signed in, and wakes an idle editor for the next time
        void KeepFresh();
        void Refresh();

        ArtSourcesPanelView _view;
        ArtGenSession* _session = nullptr;
        Optional<std::chrono::steady_clock::time_point> _askedAt;

        // The keys of the last refresh
        bool _stale = true;
        uint64_t _sessionVersion = 0;
        uint32_t _serverVersion = 0;
        bool _connected = false;
    };

}  // namespace BECore
