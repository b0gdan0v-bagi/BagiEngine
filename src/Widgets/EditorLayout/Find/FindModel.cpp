#include "FindModel.h"

#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/SceneNodePath.h>
#include <EASTL/sort.h>
#include <Widgets/AssetBrowser/AssetEvents.h>
#include <Widgets/AssetBrowser/AssetKindIcon.h>
#include <Widgets/EditorLayout/CommandFilter.h>
#include <Widgets/EditorLayout/EditorCommandAccess.h>
#include <Widgets/EditorLayout/HotkeyMap.h>
#include <Widgets/EditorLayout/IconTable.h>
#include <Widgets/EditorLayout/PhonePanelTable.h>
#include <Widgets/Icons/IconsLucide.h>

namespace BECore {

    namespace {

        /// The name of the model's watches in a rescan of the file watcher
        constexpr StringView kWatchConsumer = "Find";

        constexpr StringView kOpenSceneMark = "Open";
        constexpr uint32_t kNoFuzzyRank = ~0U;

    }  // namespace

    FindModel::FindModel() {
        Subscribe<AssetMovedEvent, &FindModel::OnAssetMoved>(this);
    }

    void FindModel::Open(const FindSources& sources) {
        _rows.clear();
        _leftOver = {};
        _texts.Reset();
        for (const FindKind kind : {FindKind::Panel, FindKind::Scene, FindKind::Command, FindKind::Node}) {
            ItemsOf(kind).clear();
        }
        _commandRows.clear();
        _panelCommands.clear();
        _recentFiles.clear();

        TakePanels(sources);
        TakeScenes(sources);
        TakeCommands(sources);
        for (const String& path : sources.recentFiles) {
            _recentFiles.push_back(Keep(path));
        }

        CheckWatches();
        if (_catalogStale) {
            ListFiles();
        }
        _dirty = true;
    }

    bool FindModel::Update(StringView query) {
        if (_catalogStale) {
            ListFiles();
        }
        if (!_dirty && StringView(_queryText.data(), _queryText.size()) == query) {
            return false;
        }
        _queryText.assign(query.data(), query.size());
        _dirty = false;
        _query.Assign(query);
        _rows.clear();
        _leftOver = {};
        if (_query.IsEmpty()) {
            ListWithoutQuery();
        } else {
            ListMatches(query);
        }
        ++_revision;
        return true;
    }

    void FindModel::NoteChosen(const FindRow& row) {
        if (row.ending) {
            return;
        }
        const FindKey key = row.key;
        eastl::erase(_chosen, key);
        _chosen.insert(_chosen.begin(), key);
        if (_chosen.size() > kMaxChosenKept) {
            _chosen.pop_back();
        }
        _dirty = true;
    }

    StringView FindModel::Keep(StringView text) {
        char* const copy = _texts.Allocate<char>(text.size() + 1);
        eastl::copy(text.begin(), text.end(), copy);
        copy[text.size()] = '\0';
        return StringView(copy, text.size());
    }

    void FindModel::Add(FindKind kind, PoolString name, uint64_t node, StringView title, StringView detail, const char* icon) {
        ItemsOf(kind).push_back(Item{FindRow{FindKey{kind, name, node}, title, detail, icon, false}, {}});
    }

    void FindModel::TakePanels(const FindSources& sources) {
        for (const PanelListRow& row : sources.panels) {
            // Also of a panel the layout hides: its command would only say that it cannot be shown
            if (!row.command.empty()) {
                _panelCommands.push_back(row.command);
            }
            if (sources.paged && GetPhonePolicy(row.id) == PhonePolicy::Hidden) {
                continue;
            }
            const EditorCommand* const command = row.command.empty() ? nullptr : FindEditorCommand(StringView(row.command));
            const StringView tab = Keep(row.title);
            const char* const icon = FindIcon(row.icon);
            Add(FindKind::Panel, row.id, 0, command != nullptr ? Keep(command->title) : tab, Keep(row.line), icon != nullptr ? icon : ICON_LC_APP_WINDOW);
            ItemsOf(FindKind::Panel).back().secondTitle = tab;
        }
    }

    void FindModel::TakeScenes(const FindSources& sources) {
        if (sources.scenes == nullptr || sources.remote) {
            return;
        }
        Scene* const active = sources.scenes->GetActiveScene();
        if (!sources.playing) {
            for (const IntrusivePtr<Scene>& scene : sources.scenes->GetScenes()) {
                const PoolString name = scene->GetName();
                Add(FindKind::Scene, name, 0, name.ToStringView(), scene.Get() == active ? kOpenSceneMark : StringView{}, IconOfAssetKind(AssetKind::Scene));
            }
        }
        if (active != nullptr) {
            String path;
            TakeNodes(active->GetRootNode(), path);
        }
    }

    void FindModel::TakeNodes(const SceneNode& parent, String& path) {
        const StringView parentPath = parent.GetChildren().empty() ? StringView{} : Keep(path);
        const size_t length = path.size();
        for (const auto& child : parent.GetChildren()) {
            const PoolString name = child->GetName();
            if (!name.Empty()) {
                Add(FindKind::Node, name, child->GetRuntimeId(), name.ToStringView(), parentPath, IconOfNode(*child));
            }
            if (child->GetChildren().empty()) {
                continue;
            }
            if (length > 0) {
                path.push_back('/');
            }
            AppendSceneNodeSegment(path, parent, *child);
            TakeNodes(*child, path);
            path.resize(length);
        }
    }

    void FindModel::TakeCommands(const FindSources& sources) {
        for (const EditorCommand& command : sources.commands) {
            const StringView id = command.id.ToStringView();
            const bool ofAPanel = eastl::any_of(_panelCommands.begin(), _panelCommands.end(), [id](const String& panelCommand) { return StringView(panelCommand) == id; });
            if (ofAPanel || !_reach.CanRun(command)) {
                continue;
            }
            EditorCommand& kept = _commandRows.emplace_back(command);
            // An app's titles are made again when its rows change
            kept.title = Keep(command.title);

            String detail(EditorCommandCategoryTitle(command.category));
            if (const Optional<KeyChord> chord = sources.hotkeys != nullptr ? sources.hotkeys->GetChord(command.id) : std::nullopt) {
                detail.append(", ");
                detail.append(ToString(*chord));
            }
            Add(FindKind::Command, command.id, 0, kept.title, Keep(detail), ICON_LC_COMMAND);
            ItemsOf(FindKind::Command).back().row.ending = FindEndingRow(id, {}) != nullptr;
        }
    }

    void FindModel::CheckWatches() {
        for (const PoolString mount : GetAssetMounts()) {
            WatchMount(mount);
        }
        FileWatcher& watcher = _watcher != nullptr ? *_watcher : CoreManager::GetFileWatcher();
        for (Watch& watch : _watches) {
            if (!watch.handle.IsActive()) {
                watch.handle = watcher.WatchFolder(watch.mount.ToStringView(), [this](FileChange&) { _catalogStale = true; }, kWatchConsumer);
                _catalogStale = true;
            }
        }
    }

    void FindModel::WatchMount(PoolString mount) {
        const bool watched = eastl::any_of(_watches.begin(), _watches.end(), [mount](const Watch& watch) { return watch.mount == mount; });
        if (!watched) {
            _watches.push_back(Watch{mount, {}});
        }
    }

    void FindModel::ListFiles() {
        _catalog.Rebuild(_fileSystem != nullptr ? *_fileSystem : CoreManager::GetFileSystem());
        _catalogStale = false;
        ++_catalogRevision;
        _dirty = true;
        // The mounts a registered config file adds are its folders without a parent
        for (const AssetFolder& folder : _catalog.GetFolders()) {
            if (folder.depth == 0) {
                WatchMount(folder.path);
            }
        }
        // The rows of the old list view these items
        _rows.clear();
        Vector<Item>& files = ItemsOf(FindKind::File);
        files.clear();
        files.reserve(_catalog.GetFiles().size());
        for (const AssetFile& file : _catalog.GetFiles()) {
            // Views into the pool, which never frees: the name ends the path, so a zero follows it
            const StringView path = file.path.ToStringView();
            Add(FindKind::File, file.path, 0, PathFilename(path), PathParent(path), IconOfAssetKind(file.kind));
        }
    }

    void FindModel::OnAssetMoved(const AssetMovedEvent& /*event*/) {
        _catalogStale = true;
    }

    void FindModel::ListMatches(StringView query) {
        FilterCommandsInto(query, {_commandRows.data(), _commandRows.size()}, _fuzzy);
        _fuzzyRanks.assign(_commandRows.size(), kNoFuzzyRank);
        for (size_t rank = 0; rank < _fuzzy.size(); ++rank) {
            _fuzzyRanks[static_cast<size_t>(_fuzzy[rank] - _commandRows.data())] = static_cast<uint32_t>(rank);
        }

        _hits.clear();
        for (size_t slot = 0; slot < kKindCount; ++slot) {
            const auto kind = static_cast<FindKind>(slot);
            const Vector<Item>& items = _items[slot];
            const size_t first = _hits.size();
            for (size_t i = 0; i < items.size(); ++i) {
                const Item& item = items[i];
                FindHit hit{FindTier::Fuzzy, kind, item.row.ending, 0, static_cast<uint32_t>(i), item.row.title, item.row.detail};
                if (const Optional<FindTier> tier = MatchFind(_query, {item.row.title, item.secondTitle, item.row.detail})) {
                    hit.tier = *tier;
                } else if (kind == FindKind::Command && _fuzzyRanks[i] != kNoFuzzyRank) {
                    hit.fuzzyRank = _fuzzyRanks[i];
                } else {
                    continue;
                }
                _hits.push_back(hit);
            }
            const size_t cap = kind == FindKind::File ? kMaxFilesShown : kMaxNodesShown;
            if ((kind == FindKind::File || kind == FindKind::Node) && _hits.size() - first > cap) {
                eastl::partial_sort(_hits.begin() + first, _hits.begin() + first + cap, _hits.end(), &FindHitBefore);
                _leftOver[slot] = _hits.size() - first - cap;
                _hits.resize(first + cap);
            }
        }
        eastl::sort(_hits.begin(), _hits.end(), &FindHitBefore);
        for (const FindHit& hit : _hits) {
            _rows.push_back(_items[static_cast<size_t>(hit.kind)][hit.index].row);
        }
    }

    void FindModel::ListWithoutQuery() {
        for (const FindKey& key : _chosen) {
            if (const Item* const item = FindItem(key)) {
                AddRow(item->row);
            }
        }
        for (const StringView path : _recentFiles) {
            if (const AssetFile* const file = _catalog.Find(path)) {
                AddRow(ItemsOf(FindKind::File)[static_cast<size_t>(file - _catalog.GetFiles().data())].row);
            }
        }
        for (const Item& item : ItemsOf(FindKind::Scene)) {
            AddRow(item.row);
        }
        for (const bool ending : {false, true}) {
            for (const Item& item : ItemsOf(FindKind::Command)) {
                if (item.row.ending == ending) {
                    AddRow(item.row);
                }
            }
        }
    }

    const FindModel::Item* FindModel::FindItem(const FindKey& key) const {
        const Vector<Item>& items = _items[static_cast<size_t>(key.kind)];
        const auto found = eastl::find_if(items.begin(), items.end(), [&key](const Item& item) { return item.row.key == key; });
        return found != items.end() ? &*found : nullptr;
    }

    void FindModel::AddRow(const FindRow& row) {
        const bool listed = eastl::any_of(_rows.begin(), _rows.end(), [&row](const FindRow& other) { return other.key == row.key; });
        if (!listed) {
            _rows.push_back(row);
        }
    }

}  // namespace BECore
