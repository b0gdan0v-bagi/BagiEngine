#pragma once

#include <BECore/File/Path.h>
#include <BECore/Types/Types.h>
#include <Widgets/EditorLayout/IEditorLayoutHost.h>
#include <Widgets/EditorLayout/PanelShell/PanelList.h>
#include <Widgets/EditorLayout/PhoneLayoutModel.h>

namespace BECore::Tests {

    /// The text a fake host saves as the current layout: it has the dock section that LooksLikeLayoutText asks for
    inline constexpr StringView kProbeLayoutText = "[Docking][Data]\nDockSpace ID=0x1 Pos=0,0 Size=100,100\n";

    /// An IEditorLayoutHost over the folder of a test: a real EditorSettings and LayoutStore (each reset to none to play a host without it) and the counts of the notify calls
    class ProbeEditorLayoutHost : public IEditorLayoutHost {
    public:
        explicit ProbeEditorLayoutHost(const Path& folder) : settings(folder), layouts(folder) {
            settings->Load();
        }

        [[nodiscard]] EditorSettings* GetSettings() override {
            return settings ? &*settings : nullptr;
        }

        [[nodiscard]] LayoutStore* GetLayouts() override {
            return layouts ? &*layouts : nullptr;
        }

        [[nodiscard]] const EditorPlayModel* GetPlayModel() const override {
            return hasPlayModel ? &playModel : nullptr;
        }

        [[nodiscard]] Optional<WorkspaceId> GetActiveWorkspace() const override {
            return workspace;
        }

        [[nodiscard]] Span<const WorkspaceId> GetAppWorkspaces() const override {
            return {appWorkspaces.data(), appWorkspaces.size()};
        }

        [[nodiscard]] bool HasChatColumn() const override {
            return hasChatColumn;
        }

        [[nodiscard]] bool IsChatColumnShown() const override {
            return chatColumnShown;
        }

        void ShowChatColumn() override {
            chatColumnShown = true;
        }

        [[nodiscard]] Span<const PanelListRow> GetPanelPlaces() override {
            return {places.data(), places.size()};
        }

        [[nodiscard]] PhoneLayoutModel* GetPhonePages() override {
            return &phonePages;
        }

        std::expected<void, String> SaveCurrentLayoutAs(StringView name) override {
            if (!layouts) {
                return std::unexpected(String("no layouts folder"));
            }
            if (const auto result = layouts->Save(name, kProbeLayoutText); !result) {
                return std::unexpected(result.error().detail);
            }
            return {};
        }

        void LoadLayout(StringView name) override {
            loadedLayouts.emplace_back(name.data(), name.size());
        }

        void NotifyPreferencesChanged() override {
            ++preferencesNotified;
        }

        Optional<EditorSettings> settings;
        Optional<LayoutStore> layouts;
        /// The model the toolbar reads; the test drives it directly, as the widget's commands would
        EditorPlayModel playModel;
        bool hasPlayModel = true;
        /// The active workspace the toolbar reads; none plays a host without workspaces
        Optional<WorkspaceId> workspace = WorkspaceId(EditorWorkspace::Scene);
        /// The workspaces of the app the toolbar draws a button for
        Vector<WorkspaceId> appWorkspaces;
        /// The chat column the toolbar's button shows and the chat windows ask about
        bool hasChatColumn = false;
        Vector<PanelListRow> places;
        bool chatColumnShown = true;
        /// The pages the Phone bar lists and changes
        PhoneLayoutModel phonePages;
        /// The names `LoadLayout` was asked for, in order
        Vector<String> loadedLayouts;
        int preferencesNotified = 0;
    };

}  // namespace BECore::Tests
