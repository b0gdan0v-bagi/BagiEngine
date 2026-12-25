#include "PanelList.h"

#include <Apps/AppEditorTools.h>
#include <BECore/Utils/AsciiText.h>
#include <Widgets/AppPanel/AppEditorCommands.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/EditorLayoutKind.h>
#include <Widgets/EditorLayout/EditorPanelIds.h>
#include <Widgets/EditorLayout/EditorPanelRegistry.h>
#include <Widgets/EditorLayout/PanelShell/PanelShellModel.h>
#include <Widgets/EditorLayout/WorkspaceCatalog.h>

namespace BECore {

    namespace {

        constexpr StringView kNoGroup = "Other";
        constexpr StringView kViewportIcon = "monitor";
        constexpr StringView kViewportLine = "The scene as the app draws it, with the tools to select and move";
        constexpr StringView kDebugPanelIcon = "bug";

        StringView ViewportWindowName() {
            for (const WorkspacePanel& panel : GetWorkspacePanels()) {
                if (panel.id == EditorPanelIds::kViewport) {
                    return panel.window;
                }
            }
            return {};
        }

        /// The place of a group among the others: the menu categories in their order, then every other name
        int RankOf(StringView group) {
            const Optional<EditorCommandCategory> category = FindEditorCommandCategory(group);
            return category ? static_cast<int>(*category) : static_cast<int>(EditorCommandCategory::View) + 1;
        }

        bool StandsBefore(const PanelListRow& left, const PanelListRow& right) {
            const int leftRank = RankOf(StringView(left.group));
            const int rightRank = RankOf(StringView(right.group));
            return leftRank != rightRank ? leftRank < rightRank : StringView(left.group) < StringView(right.group);
        }

    }  // namespace

    void PanelList::SetQuery(StringView query) {
        if (StringView(_query) != query) {
            _query.assign(query.data(), query.size());
            _stale = true;
        }
    }

    void PanelList::Update(const PanelShellModel& model, const AppEditorTools* tools) {
        const uint64_t catalogVersion = PanelCatalog::GetInstance().GetVersion();
        const uint64_t toolsVersion = tools != nullptr ? tools->GetVersion() : 0;
        const IEditorPanel* const viewport = EditorPanelRegistry::GetInstance().Find(EditorPanelIds::kViewport);
        if (_stale || catalogVersion != _catalogVersion || tools != _tools || toolsVersion != _toolsVersion || viewport != _viewport) {
            _catalogVersion = catalogVersion;
            _toolsVersion = toolsVersion;
            _tools = tools;
            _viewport = viewport;
            _stale = false;
            Rebuild(tools, viewport);
        }
        const bool tabbed = !IsPagedLayout(GetActiveEditorLayout());
        for (size_t i = 0; i < _rows.size(); ++i) {
            PanelListRow& row = _rows[i];
            const Source& source = _sources[i];
            row.open = source.appPanel ? tools->GetPanels()[*source.appPanel]->open : source.panel->IsOpen();
            if (row.pinned) {
                row.pinned = model.IsPinned(row.id);
            }
            if (row.place) {
                row.place = model.GetPlace(row.id);
                row.front = tabbed ? Optional<bool>(row.open && model.IsFront(row.id)) : std::nullopt;
            }
        }
    }

    bool PanelList::Matches(const PanelListRow& row) const {
        const StringView query(_query);
        return AsciiText::ContainsIgnoreCase(StringView(row.title), query) || AsciiText::ContainsIgnoreCase(StringView(row.line), query) || AsciiText::ContainsIgnoreCase(StringView(row.group), query);
    }

    void PanelList::Rebuild(const AppEditorTools* tools, const IEditorPanel* viewport) {
        _rows.clear();
        _sources.clear();
        // After the last row of its group, so the panels of one group stay in the order they were listed
        const auto add = [this](PanelListRow row, Source source) {
            if (!Matches(row)) {
                return;
            }
            const auto after = eastl::find_if(_rows.begin(), _rows.end(), [&row](const PanelListRow& other) { return StandsBefore(row, other); });
            _sources.insert(_sources.begin() + (after - _rows.begin()), source);
            _rows.insert(after, std::move(row));
        };

        if (viewport != nullptr) {
            const EditorCommand* const command = FindEditorCommand(EditorCommandIds::kViewViewport);
            PanelListRow row;
            row.id = EditorPanelIds::kViewport;
            row.title = "Viewport";
            row.icon = kViewportIcon;
            row.line = kViewportLine;
            row.group = EditorCommandCategoryTitle(command->category);
            row.command = EditorCommandIds::kViewViewport.View();
            row.window = ViewportWindowName();
            add(std::move(row), Source{viewport, std::nullopt});
        }
        for (const PanelCatalogEntry& entry : PanelCatalog::GetInstance().GetEntries()) {
            // Of two panels of one id only the first counts
            if (entry.panel == nullptr || PanelCatalog::GetInstance().Find(entry.id) != &entry) {
                continue;
            }
            PanelListRow row;
            row.id = entry.id;
            row.title = entry.label;
            row.icon = entry.icon;
            row.line = entry.description;
            row.group = entry.category.empty() ? String(kNoGroup) : entry.category;
            row.command = entry.command;
            row.window = entry.window;
            row.pinned = false;
            row.place = entry.place;
            add(std::move(row), Source{entry.panel, std::nullopt});
        }
        if (tools != nullptr) {
            const StringView prefix(tools->GetPrefix());
            for (size_t i = 0; i < tools->GetPanels().size(); ++i) {
                const AppToolPanel& panel = tools->GetPanels()[i]->panel;
                PanelListRow row;
                row.command = MakeAppPanelViewCommand(prefix, StringView(panel.id));
                row.id = PoolString::Intern(StringView(row.command));
                row.title = panel.title.empty() ? panel.id : panel.title;
                // The part of the name AppEditorPanels makes that ImGui hashes, whatever the title
                row.window = Format("###AppPanel/{}/{}", prefix, panel.id);
                row.icon = kDebugPanelIcon;
                row.line = Format("A debug panel of {}", tools->GetAppName().ToStringView());
                row.group = EditorCommandCategoryTitle(EditorCommandCategory::App);
                add(std::move(row), Source{nullptr, i});
            }
        }
    }

}  // namespace BECore
