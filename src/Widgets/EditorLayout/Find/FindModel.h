#pragma once

#include <BECore/FileSystem/FileWatcher.h>
#include <BECore/Memory/LinearArena.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <Events/SubscriptionHolder.h>
#include <Widgets/AssetBrowser/AssetCatalog.h>
#include <Widgets/EditorLayout/Find/CommandReach.h>
#include <Widgets/EditorLayout/Find/FindMatch.h>
#include <Widgets/EditorLayout/PanelShell/PanelList.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    class FileSystem;
    class HotkeyMap;
    class SceneManager;
    struct AssetMovedEvent;

    /// What a row of the search stands for; it names the same thing in a later snapshot
    struct FindKey {
        FindKind kind = FindKind::Panel;
        /// The id of the panel or the command, the name of the scene or the node, the virtual path of the file
        PoolString name;
        /// The runtime id of a node; 0 for the other kinds
        uint64_t node = 0;

        [[nodiscard]] bool operator==(const FindKey&) const = default;
    };

    /// One row of the search. Its texts are the model's and last until the next `Open` or `Update` that makes the rows again
    struct FindRow {
        FindKey key;
        /// Followed by a zero, so it is a C string
        StringView title;
        /// The panel's line, "Open" for the open scene, the folder of a file, the path of a node's parent, the category and chord of a command. No C string
        StringView detail;
        const char* icon = "";
        /// Running it ends the session, so it is never what a plain Enter runs
        bool ending = false;
    };

    /// What the search is filled from, read by `FindModel::Open` alone
    struct FindSources {
        /// `IEditorLayoutHost::GetPanelPlaces()`
        Span<const PanelListRow> panels;
        /// The layout shows one panel at a time, so the panels it hides are not offered
        bool paged = false;
        /// The editor's table and the app's rows
        Span<const EditorCommand> commands;
        /// For the chord a command's detail names; may be null
        const HotkeyMap* hotkeys = nullptr;
        /// For the scenes and the nodes of the active one; null: neither
        const SceneManager* scenes = nullptr;
        /// The Play session blocks a switch of scenes
        bool playing = false;
        /// The editor shows an attached program, so the local scenes and nodes are not offered
        bool remote = false;
        /// The files chosen last, newest first (`EditorPreferences::recentFiles`)
        Span<const String> recentFiles;
    };

    /**
     * @brief The editor's search over panels, scenes, content files, nodes of the open scene and commands, with no ImGui
     *
     * Files and nodes are found by a query, only the best of them; without one they are listed when chosen before or recent. Main thread only.
     */
    class FindModel : public SubscriptionHolder {
    public:
        static constexpr size_t kMaxFilesShown = 30;
        static constexpr size_t kMaxNodesShown = 30;
        static constexpr size_t kMaxChosenKept = 8;

        FindModel();
        ~FindModel() override = default;

        /// The files are listed from @p fileSystem in place of the program's, for a test; it outlives the model
        void SetFileSystem(const FileSystem& fileSystem) {
            _fileSystem = &fileSystem;
        }

        /// The folders are watched by @p watcher in place of the program's, for a test; before the first `Open`, and it outlives the model
        void SetWatcher(FileWatcher& watcher) {
            _watcher = &watcher;
        }

        /// Takes the snapshot the search works on until the next call; the rows are gone until `Update`
        void Open(const FindSources& sources);

        /// Makes the rows of @p query when it, the snapshot or the list of files moved since they were made; answers whether it did
        bool Update(StringView query);

        [[nodiscard]] Span<const FindRow> GetRows() const {
            return {_rows.data(), _rows.size()};
        }

        /// How many matches of @p kind the rows leave out; only files and nodes are capped
        [[nodiscard]] size_t GetLeftOver(FindKind kind) const {
            return _leftOver[static_cast<size_t>(kind)];
        }

        /// Moves whenever the rows were made again
        [[nodiscard]] uint32_t GetRevision() const {
            return _revision;
        }

        /// Moves whenever the content files were listed again
        [[nodiscard]] uint32_t GetCatalogRevision() const {
            return _catalogRevision;
        }

        /// @p row was chosen through the search: an empty query lists it first, unless it ends the session
        void NoteChosen(const FindRow& row);

    private:
        /// A thing that can be found; the second title is what a panel's tab reads
        struct Item {
            FindRow row;
            StringView secondTitle;
        };

        struct Watch {
            PoolString mount;
            FileWatchHandle handle;
        };

        static constexpr size_t kKindCount = EnumUtils<FindKind>::Count();

        [[nodiscard]] Vector<Item>& ItemsOf(FindKind kind) {
            return _items[static_cast<size_t>(kind)];
        }

        /// A copy of @p text in the snapshot's memory, followed by a zero
        [[nodiscard]] StringView Keep(StringView text);
        void Add(FindKind kind, PoolString name, uint64_t node, StringView title, StringView detail, const char* icon);

        void TakePanels(const FindSources& sources);
        void TakeScenes(const FindSources& sources);
        void TakeCommands(const FindSources& sources);
        /// The named nodes below @p parent, whose own path is @p path
        void TakeNodes(const SceneNode& parent, String& path);

        /// Watches what is not watched and marks the list of files stale for it, since a change there went unseen
        void CheckWatches();
        void WatchMount(PoolString mount);
        void ListFiles();
        void OnAssetMoved(const AssetMovedEvent& event);

        void ListMatches(StringView query);
        void ListWithoutQuery();
        [[nodiscard]] const Item* FindItem(const FindKey& key) const;
        /// Appends the row unless the rows hold its key
        void AddRow(const FindRow& row);

        const FileSystem* _fileSystem = nullptr;
        FileWatcher* _watcher = nullptr;

        LinearArena _texts{"FindModel"};
        Array<Vector<Item>, kKindCount> _items;
        /// The commands that can run, at the indices of their items; what the palette's subsequence match reads
        Vector<EditorCommand> _commandRows;
        /// The commands of the panels, which are not listed again
        Vector<String> _panelCommands;
        Vector<StringView> _recentFiles;
        CommandReach _reach;

        AssetCatalog _catalog;
        uint32_t _catalogRevision = 0;
        bool _catalogStale = true;

        Vector<FindKey> _chosen;  // newest first

        FindQuery _query;
        /// The text the rows were made for
        String _queryText;
        bool _dirty = true;
        Vector<FindRow> _rows;
        Array<size_t, kKindCount> _leftOver{};
        uint32_t _revision = 0;
        // Kept so that a new query allocates only while they grow
        Vector<FindHit> _hits;
        Vector<const EditorCommand*> _fuzzy;
        Vector<uint32_t> _fuzzyRanks;

        Vector<Watch> _watches;  // last: their callbacks write the members above
    };

}  // namespace BECore
