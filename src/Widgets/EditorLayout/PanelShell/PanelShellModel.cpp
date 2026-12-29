#include "PanelShellModel.h"

#include <BECore/Control/ControlParams.h>
#include <BECore/Control/JsonTape.h>
#include <BECore/Control/JsonView.h>
#include <BECore/Control/JsonWriter.h>
#include <Widgets/EditorLayout/EditorPanelIds.h>

namespace BECore {

    namespace {

        constexpr int kFileVersion = 1;

        constexpr StringView kVersionKey = "version";
        constexpr StringView kChatKey = "chat";
        constexpr StringView kPresetKey = "preset";
        constexpr StringView kLeftWidthKey = "leftWidth";
        constexpr StringView kBottomHeightKey = "bottomHeight";
        constexpr StringView kChatWidthKey = "chatWidth";
        constexpr StringView kRightBottomHeightKey = "rightBottomHeight";
        constexpr StringView kOrderKey = "order";
        constexpr StringView kPanelsKey = "panels";
        constexpr StringView kStartDueKey = "startDue";  // written only while the start layout is due
        constexpr StringView kOpenKey = "open";
        constexpr StringView kPlaceKey = "place";
        constexpr StringView kPinKey = "pin";
        constexpr StringView kAppPinKey = "appPin";
        constexpr StringView kFrontDueKey = "frontDue";
        constexpr StringView kWholePinsKey = "wholePins";  // written only while a workspace's pins are all there are
        constexpr StringView kFrontKey = "front";          // of a layout's state alone

        // How a save over another editor's text merges; every other member is one value
        constexpr Array<EditorMergeRule, 1> kMergeRules = {{{kPanelsKey, EditorMergeKind::Object}}};
        // A model that never read the file has no order of the open panels to replace theirs with: it only adds those it opened
        constexpr Array<EditorMergeRule, 2> kUnreadMergeRules = {{{kPanelsKey, EditorMergeKind::Object}, {kOrderKey, EditorMergeKind::OldestFirstList, ~size_t{0}}}};

        /// The section of a saved layout, after ImGui's own, and the one line it holds: compact JSON has no line break
        constexpr StringView kLayoutSection = "[PanelShell][State]";
        constexpr StringView kLayoutStateKey = "State=";

        constexpr StringView kMovedToFiles = "Config Editor and Sprite Library are now part of Files";
        constexpr StringView kScenesMoved = "The Scenes panel is now the list of the scene button in the top bar";

        /// A panel the editor no longer has and the sentence that says where what it did went
        struct RetiredPanel {
            StringView id;
            StringView notice;
        };

        /// What is stored of these is dropped, not kept as that of a panel another run may have
        constexpr Array<RetiredPanel, 3> kRetiredPanels = {{{"ConfigEditor", kMovedToFiles}, {"SpriteLibrary", kMovedToFiles}, {"Scenes", kScenesMoved}}};

        const RetiredPanel* FindRetired(StringView id) {
            const auto found = eastl::find_if(kRetiredPanels.begin(), kRetiredPanels.end(), [id](const RetiredPanel& panel) { return panel.id == id; });
            return found != kRetiredPanels.end() ? found : nullptr;
        }

        /// The text of the state of the last section; nothing when there is none
        Optional<StringView> FindLayoutState(StringView layoutText) {
            const size_t section = layoutText.rfind(kLayoutSection);
            if (section == StringView::npos) {
                return std::nullopt;
            }
            const size_t key = layoutText.find(kLayoutStateKey, section + kLayoutSection.size());
            if (key == StringView::npos) {
                return std::nullopt;
            }
            const size_t start = key + kLayoutStateKey.size();
            const size_t end = layoutText.find('\n', start);
            return layoutText.substr(start, end == StringView::npos ? StringView::npos : end - start);
        }

        PanelPlace PlaceOfSlot(WorkspaceSlot slot) {
            if (slot == WorkspaceSlot::Left) {
                return PanelPlace::Left;
            }
            if (slot == WorkspaceSlot::Right) {
                return PanelPlace::Right;
            }
            return slot == WorkspaceSlot::Window ? PanelPlace::Window : PanelPlace::Bottom;
        }

        template <typename T>
        void SetValue(JsonMemberMap& map, StringView key, T value) {
            map.SetWith(key, [&](JsonWriter& writer) { writer.Value(value); });
        }

        void WarnWrongType(StringView key, StringView expected) {
            LOG_WARNING("Editor settings: '{}' in {} is not {}; using the default", key, kPanelsFileName, expected);
        }

        void ReadShare(JsonView content, StringView key, float& share) {
            const Optional<JsonView> value = FindParam(content, key);
            if (!value) {
                return;
            }
            if (const Optional<double> number = value->AsDouble()) {
                share = eastl::clamp(static_cast<float>(*number), kMinDockShare, kMaxDockShare);
            } else {
                WarnWrongType(key, "a number");
            }
        }

    }  // namespace

    PanelShellModel::PanelShellModel(Path userDirectory) : _directory(std::move(userDirectory)) {}

    bool PanelShellModel::Load(UserFileRetry::Clock::time_point now) {
        if (_directory.Empty()) {
            return false;
        }
        String fileText;
        JsonTape tape;
        const UserFileState state = _file.Read(_directory / kPanelsFileName, fileText, tape);
        _retry.Succeed();
        _unread = state == UserFileState::Unreadable;
        _refused = false;
        if (state != UserFileState::Text) {
            // The start layout of a first start would be saved over the panels of a person whose file is only held
            if (_unread) {
                _startDue = false;
                _retry.Fail(kPanelsFileName, now);
            }
            _file.SetBase(BuildContent(true));
            return false;
        }
        TakeFile(JsonView(tape, 0));
        return true;
    }

    void PanelShellModel::TakeFile(JsonView content) {
        _extra.Assign(content, {kVersionKey, kChatKey, kPresetKey, kLeftWidthKey, kBottomHeightKey, kChatWidthKey, kRightBottomHeightKey, kOrderKey, kPanelsKey, kStartDueKey, kWholePinsKey});
        ReadContent(content, false);
        _startDue = false;
        if (const Optional<JsonView> due = FindParam(content, kStartDueKey)) {
            if (const Optional<bool> value = due->AsBool()) {
                _startDue = *value;
            } else {
                WarnWrongType(kStartDueKey, "true or false");
            }
        }
        _file.SetBase(BuildContent(true));
    }

    String PanelShellModel::AppendLayoutState(StringView layoutText) const {
        String text(layoutText.data(), layoutText.size());
        text.append(kLayoutSection.data(), kLayoutSection.size());
        text.push_back('\n');
        text.append(kLayoutStateKey.data(), kLayoutStateKey.size());
        String state;
        JsonWriter writer(state);
        JsonMemberMap content = BuildContent(false);
        content.SetWith(kFrontKey, [&](JsonWriter& list) {
            list.BeginArray();
            for (const Record& record : _records) {
                if (record.listed && record.shown && record.front) {
                    list.Value(record.id);
                }
            }
            list.EndArray();
        });
        content.Write(writer);
        text += state;
        text += "\n\n";
        return text;
    }

    bool PanelShellModel::HasLayoutState(StringView layoutText) {
        return FindLayoutState(layoutText).has_value();
    }

    bool PanelShellModel::TakeLayoutState(StringView layoutText) {
        const Optional<StringView> state = FindLayoutState(layoutText);
        if (!state) {
            return false;
        }
        JsonTape tape;
        if (const auto parsed = tape.Parse(*state); !parsed || !JsonView(tape, 0).IsObject()) {
            LOG_WARNING("Editor: the panel state of the layout does not parse; the panels stay as they are");
            return false;
        }
        _preset = PoolString();
        // The workspace's layer and the waiting tabs are part of the layout as a whole, unmentioned panels' too
        _wholePins = false;
        for (Record& record : _records) {
            record.appPin.reset();
            record.frontDue = false;
        }
        ReadContent(JsonView(tape, 0), true);
        if (const Optional<JsonView> front = FindParam(JsonView(tape, 0), kFrontKey); front && front->IsArray()) {
            String text;
            for (const JsonView item : front->Items()) {
                if (item.IsString()) {
                    item.ReadText(text);
                    if (FindRetired(StringView(text)) == nullptr) {
                        Obtain(PoolString::Intern(StringView(text))).frontDue = true;
                    }
                }
            }
        }
        _startDue = false;
        _changed = true;
        RebuildRail();
        return true;
    }

    void PanelShellModel::ReadContent(JsonView content, bool fromLayout) {
        String text;
        if (const Optional<JsonView> chat = FindParam(content, kChatKey)) {
            if (const Optional<bool> shown = chat->AsBool()) {
                _chatShown = *shown;
            } else {
                WarnWrongType(kChatKey, "true or false");
            }
        }
        if (const Optional<JsonView> preset = FindParam(content, kPresetKey)) {
            if (preset->IsString()) {
                preset->ReadText(text);
                _preset = PoolString::Intern(StringView(text));
            } else {
                WarnWrongType(kPresetKey, "a text");
            }
        }
        if (const Optional<JsonView> whole = FindParam(content, kWholePinsKey)) {
            if (const Optional<bool> value = whole->AsBool()) {
                _wholePins = *value;
            } else {
                WarnWrongType(kWholePinsKey, "true or false");
            }
        }
        ReadShare(content, kLeftWidthKey, _leftWidth);
        ReadShare(content, kBottomHeightKey, _bottomHeight);
        ReadShare(content, kChatWidthKey, _chatWidth);
        ReadShare(content, kRightBottomHeightKey, _rightBottomHeight);

        if (const Optional<JsonView> panels = FindParam(content, kPanelsKey)) {
            if (!panels->IsObject()) {
                WarnWrongType(kPanelsKey, "an object");
            } else {
                for (const JsonMember member : panels->Members()) {
                    member.key.ReadText(text);
                    if (const RetiredPanel* const retired = FindRetired(StringView(text))) {
                        if (eastl::find(_retiredNotices.begin(), _retiredNotices.end(), retired->notice) == _retiredNotices.end()) {
                            _retiredNotices.push_back(retired->notice);
                        }
                        _changed = true;
                        continue;
                    }
                    if (!member.value.IsObject()) {
                        WarnWrongType(StringView(text), "an object");
                        continue;
                    }
                    Record& record = Obtain(PoolString::Intern(StringView(text)));
                    if (fromLayout) {
                        record.place.reset();
                        record.pin.reset();
                        // As after a restart: the screen is set by the flag, and neither a move nor an opening of a tab is seen in it
                        record.sighted = false;
                        record.follows = false;
                        record.moved = false;
                        record.seenPlace.reset();
                        if (const auto found = eastl::find(_order.begin(), _order.end(), record.id); found != _order.end()) {
                            _order.erase(found);
                        }
                    }
                    record.extra.Assign(member.value, {kOpenKey, kPlaceKey, kPinKey, kAppPinKey, kFrontDueKey});
                    if (const Optional<JsonView> open = FindParam(member.value, kOpenKey)) {
                        record.open = open->AsBool();
                        record.openUnchosen = false;
                        if (!record.open) {
                            WarnWrongType(kOpenKey, "true or false");
                        }
                    }
                    if (const Optional<JsonView> place = FindParam(member.value, kPlaceKey)) {
                        String name;
                        place->ReadText(name);
                        const Optional<PanelPlace> read = EnumUtils<PanelPlace>::Cast(StringView(name));
                        if (place->IsString() && read && *read != PanelPlace::Default) {
                            record.place = read;
                        } else {
                            WarnWrongType(kPlaceKey, "Left, Bottom, Window or Right");
                        }
                    }
                    const auto readPin = [&member](StringView key, Optional<uint32_t>& pin) {
                        if (const Optional<JsonView> value = FindParam(member.value, key)) {
                            if (const Optional<uint64_t> number = value->AsUint64()) {
                                pin = static_cast<uint32_t>(*number);
                            } else {
                                WarnWrongType(key, "a number from 0");
                            }
                        }
                    };
                    readPin(kPinKey, record.pin);
                    readPin(kAppPinKey, record.appPin);
                    if (const Optional<JsonView> due = FindParam(member.value, kFrontDueKey)) {
                        if (const Optional<bool> value = due->AsBool()) {
                            record.frontDue = *value;
                        } else {
                            WarnWrongType(kFrontDueKey, "true or false");
                        }
                    }
                }
            }
        }

        if (const Optional<JsonView> order = FindParam(content, kOrderKey)) {
            if (!order->IsArray()) {
                WarnWrongType(kOrderKey, "a list");
            } else {
                for (const JsonView item : order->Items()) {
                    if (!item.IsString()) {
                        WarnWrongType(kOrderKey, "a list of panel ids");
                        continue;
                    }
                    item.ReadText(text);
                    const PoolString id = PoolString::Intern(StringView(text));
                    const Record* const record = Find(id);
                    if (record != nullptr && record->open.value_or(false) && eastl::find(_order.begin(), _order.end(), id) == _order.end()) {
                        _order.push_back(id);
                    }
                }
            }
        }
    }

    bool PanelShellModel::Save(UserFileRetry::Clock::time_point now, uint32_t lockWaitMs) {
        if (_directory.Empty()) {
            return false;
        }
        // The caller saves whenever IsChanged(), which after a failed write would be every frame: Retry tries that one again
        _changed = false;
        const Span<const EditorMergeRule> rules =
            _unread ? Span<const EditorMergeRule>(kUnreadMergeRules.data(), kUnreadMergeRules.size()) : Span<const EditorMergeRule>(kMergeRules.data(), kMergeRules.size());
        const std::expected<void, String> written = _file.Write(_directory / kPanelsFileName, BuildContent(false), BuildContent(true), rules, &_copyDue, lockWaitMs);
        if (!written) {
            if (!_refused) {
                LOG_ERROR("Editor settings: {}", written.error());
            }
            _refused = true;
            _retry.Fail(kPanelsFileName, now);
            return false;
        }
        _refused = false;
        if (!_unread) {
            _retry.Succeed();
        }
        return true;
    }

    bool PanelShellModel::Retry(UserFileRetry::Clock::time_point now) {
        bool taken = false;
        if (_retry.IsDue(now)) {
            taken = RetryFile(now);
            if (!_unread && !_refused) {
                _retry.Succeed();
            }
        }
        _retry.Update();
        return taken;
    }

    bool PanelShellModel::RetryFile(UserFileRetry::Clock::time_point now) {
        const Path path = _directory / kPanelsFileName;
        // Asked first: a read or a save of a held file would log at every try
        if (ReadUserFile(path).state == UserFileState::Unreadable) {
            _retry.Fail(kPanelsFileName, now);
            return false;
        }
        // A file nothing was changed for here is not rewritten
        if (_file.IsChanged(BuildContent(true)) && !Save(now, kEditorFileLockRetryWaitMs)) {
            return false;
        }
        _refused = false;
        if (!_unread) {
            return false;
        }
        String fileText;
        JsonTape tape;
        const UserFileState state = _file.Read(path, fileText, tape);
        if (state == UserFileState::Unreadable) {
            _retry.Fail(kPanelsFileName, now);
            return false;
        }
        _unread = false;
        if (state != UserFileState::Text) {
            _file.SetBase(BuildContent(true));
            return false;
        }
        // The order is the file's; Note adds the panels that are open and it does not name
        _order.clear();
        TakeFile(JsonView(tape, 0));
        RebuildRail();
        FollowStored();
        return true;
    }

    void PanelShellModel::Flush() {
        const bool unwritten = !_directory.Empty() && (_changed || ((_unread || _refused) && _file.IsChanged(BuildContent(true))));
        if (unwritten && !Save()) {
            LOG_WARNING("Editor settings: the changes of '{}' are lost", kPanelsFileName);
        }
    }

    JsonMemberMap PanelShellModel::BuildContent(bool chosenOnly) const {
        JsonMemberMap panels;
        for (const Record& record : _records) {
            JsonMemberMap entry = record.extra;
            if (record.open && !(chosenOnly && record.openUnchosen)) {
                SetValue(entry, kOpenKey, *record.open);
            }
            if (record.place) {
                SetValue(entry, kPlaceKey, EnumUtils<PanelPlace>::ToPoolString(*record.place).ToStringView());
            }
            if (record.pin) {
                SetValue(entry, kPinKey, *record.pin);
            }
            if (record.appPin) {
                SetValue(entry, kAppPinKey, *record.appPin);
            }
            if (record.frontDue) {
                SetValue(entry, kFrontDueKey, true);
            }
            if (!entry.Empty()) {
                panels.SetWith(record.id.ToStringView(), [&](JsonWriter& writer) { entry.Write(writer); });
            }
        }
        JsonMemberMap content = _extra;
        SetValue(content, kVersionKey, kFileVersion);
        SetValue(content, kChatKey, _chatShown);
        if (_startDue) {
            SetValue(content, kStartDueKey, true);
        }
        if (_wholePins) {
            SetValue(content, kWholePinsKey, true);
        }
        if (!_preset.Empty()) {
            SetValue(content, kPresetKey, _preset.ToStringView());
        }
        SetValue(content, kLeftWidthKey, _leftWidth);
        SetValue(content, kBottomHeightKey, _bottomHeight);
        SetValue(content, kChatWidthKey, _chatWidth);
        SetValue(content, kRightBottomHeightKey, _rightBottomHeight);
        content.SetWith(kOrderKey, [&](JsonWriter& writer) {
            writer.BeginArray();
            for (const PoolString& id : _order) {
                if (const Record* const record = Find(id); !chosenOnly || record == nullptr || !record->openUnchosen) {
                    writer.Value(id);
                }
            }
            writer.EndArray();
        });
        content.SetWith(kPanelsKey, [&](JsonWriter& writer) { panels.Write(writer); });
        return content;
    }

    void PanelShellModel::SetPanels(Span<const PanelCatalogEntry> panels) {
        for (Record& record : _records) {
            record.listed = false;
        }
        for (const PanelCatalogEntry& entry : panels) {
            Record& record = Obtain(entry.id);
            record.listed = true;
            record.byCommand = !entry.command.empty();
            record.defaultPlace = entry.place;
            record.defaultPin = entry.pin;
        }
        for (Record& record : _records) {
            if (!record.listed) {
                record.sighted = false;
                record.follows = false;
                record.shown = false;
                record.front = false;
                record.moved = false;
                record.seenPlace.reset();
            }
        }
        RebuildRail();
    }

    void PanelShellModel::FollowStored() {
        for (Record& record : _records) {
            record.follows = false;
        }
    }

    const PanelOrders& PanelShellModel::Note(Span<const PanelSighting> sightings) {
        _orders.open.clear();
        _orders.close.clear();
        _orders.front.clear();
        // The panel that takes a column, by its place: of those that came there, the one opened last
        struct Taker {
            Optional<size_t> panel;
            bool moved = false;  // by a command, which wins over the order of opening
        };
        Array<Taker, EnumUtils<PanelPlace>::Count()> takers;
        for (const PanelSighting& sighting : sightings) {
            const Optional<size_t> index = FindIndex(sighting.id);
            if (!index || !_records[*index].listed) {
                continue;
            }
            Record& record = _records[*index];
            bool open = sighting.open;
            if (!record.follows) {
                record.follows = true;
                if (sighting.kept && record.open) {
                    open = *record.open;
                }
            }
            const bool moved = std::exchange(record.moved, false);
            open = open || moved;
            const bool turned = open && !record.shown;
            // The first word about a panel is not an opening: the tab ImGui kept selected stays
            const bool reopened = turned && record.sighted;
            record.sighted = true;
            bool arrived = turned || moved;
            if (sighting.open && record.shown && record.seenPlace && sighting.place && *sighting.place != *record.seenPlace) {
                if (PlaceOf(record) != *sighting.place) {
                    record.place = *sighting.place;
                    _changed = true;
                }
                arrived = true;
            }
            // Closed while it waited for its window: the tab is wanted no more
            if (record.shown && !open && record.frontDue) {
                record.frontDue = false;
                _changed = true;
            }
            StoreOpen(record, open, true);
            record.shown = open;
            record.front = sighting.open && sighting.front;
            // A window that has no place for a frame, as in the middle of a move, still counts from the one it had
            if (!sighting.open || sighting.place) {
                record.seenPlace = sighting.open ? sighting.place : std::nullopt;
            }

            if (reopened && PlaceOf(record) == PanelPlace::Bottom) {
                _orders.front.push_back(record.id);
            }
            if (const PanelPlace place = PlaceOf(record); open && arrived && IsDockColumn(place)) {
                Taker& taker = takers[static_cast<size_t>(place)];
                if (!taker.moved && (moved || !taker.panel || eastl::find(_order.begin(), _order.end(), _records[*taker.panel].id) < eastl::find(_order.begin(), _order.end(), record.id))) {
                    taker = {*index, moved};
                }
            }
        }
        for (const Taker& taker : takers) {
            if (taker.panel) {
                TakeColumn(*taker.panel, true);
            }
        }

        for (const PanelSighting& sighting : sightings) {
            const Record* const record = Find(sighting.id);
            if (record != nullptr && record->listed && record->shown != sighting.open) {
                (record->shown ? _orders.open : _orders.close).push_back(record->id);
            }
        }
        // A window that appears takes the tab of its node, so the tab a panel is owed waits for its own window and for those still to be opened
        if (_orders.open.empty()) {
            for (const PanelSighting& sighting : sightings) {
                const Optional<size_t> index = FindIndex(sighting.id);
                if (index && _records[*index].frontDue && _records[*index].listed && sighting.open && sighting.place) {
                    _records[*index].frontDue = false;
                    _changed = true;
                    _orders.front.push_back(sighting.id);
                }
            }
        }
        if (_railDue) {
            RebuildRail();
        }
        return _orders;
    }

    Optional<PanelPress> PanelShellModel::Press(PoolString id) const {
        const Record* const record = Find(id);
        if (record == nullptr || !record->listed) {
            return std::nullopt;
        }
        if (!record->shown) {
            return PanelPress::Open;
        }
        // A window of its own has no tabs over it
        if (PlaceOf(*record) != PanelPlace::Window && !record->front) {
            return PanelPress::Front;
        }
        return PanelPress::Close;
    }

    bool PanelShellModel::Pin(PoolString id) {
        const Optional<size_t> index = FindIndex(id);
        if (!index || !_records[*index].listed) {
            return false;
        }
        if (PinOf(_records[*index]) != 0) {
            return true;
        }
        Optional<uint32_t> pin;  // nothing: the order of the workspace or the asset
        if (LowerPinOf(_records[*index]) == 0) {
            pin = LastPin() + 1;
        }
        _records[*index].pin = pin;
        _changed = true;
        RebuildRail();
        return true;
    }

    bool PanelShellModel::Unpin(PoolString id) {
        const Optional<size_t> index = FindIndex(id);
        if (!index || !_records[*index].listed) {
            return false;
        }
        Record& record = _records[*index];
        if (PinOf(record) == 0) {
            return true;
        }
        record.pin = LowerPinOf(record) != 0 ? Optional<uint32_t>(0) : std::nullopt;
        _changed = true;
        RebuildRail();
        return true;
    }

    bool PanelShellModel::IsPinned(PoolString id) const {
        const Record* const record = Find(id);
        return record != nullptr && PinOf(*record) != 0;
    }

    bool PanelShellModel::IsFront(PoolString id) const {
        const Record* const record = Find(id);
        return record != nullptr && record->front;
    }

    bool PanelShellModel::Move(PoolString id, PanelPlace place) {
        ASSERT(place != PanelPlace::Default);
        const Optional<size_t> index = FindIndex(id);
        if (!index || !_records[*index].listed) {
            return false;
        }
        Record& record = _records[*index];
        record.place = place;
        StoreOpen(record, true);
        record.follows = false;
        record.moved = true;
        record.frontDue = true;
        // Where the window stands until the screen follows is no move of the person
        record.seenPlace.reset();
        _changed = true;
        if (IsDockColumn(place)) {
            TakeColumn(*index, false);
        }
        if (_railDue) {
            RebuildRail();
        }
        return true;
    }

    Optional<bool> PanelShellModel::FindOpen(PoolString id) const {
        const Record* const record = Find(id);
        return record != nullptr ? record->open : std::nullopt;
    }

    PanelPlace PanelShellModel::GetPlace(PoolString id) const {
        const Record* const record = Find(id);
        return record != nullptr ? PlaceOf(*record) : PanelPlace::Bottom;
    }

    bool PanelShellModel::IsPutInWindow(PoolString id) const {
        const Record* const record = Find(id);
        return record != nullptr && record->place == Optional<PanelPlace>(PanelPlace::Window);
    }

    void PanelShellModel::ApplyPreset(const WorkspaceCatalog& catalog, WorkspaceId preset) {
        const WorkspaceState ready = catalog.MakeReadyState(preset);
        const ReadyWorkspace definition = catalog.GetReady(preset);
        _wholePins = false;
        for (Record& record : _records) {
            record.moved = false;
            record.appPin.reset();
            record.frontDue = false;
        }
        for (const auto& [panel, open] : ready.open) {
            // The viewport is the middle of the editor, no panel beside it
            if (!open && panel != EditorPanelIds::kViewport) {
                Record& record = Obtain(panel);
                StoreOpen(record, false);
                record.follows = false;
            }
        }
        Array<Optional<PoolString>, EnumUtils<PanelPlace>::Count()> columns;  // the panel each column is given to
        for (const WorkspaceDock& dock : definition.docks) {
            if (dock.panel == EditorPanelIds::kViewport) {
                continue;
            }
            Record& record = Obtain(dock.panel);
            record.place = PlaceOfSlot(dock.slot);
            record.follows = false;
            if (!dock.open) {
                continue;
            }
            // Closed first, so that the tabs take the order of the workspace
            StoreOpen(record, false);
            StoreOpen(record, true);
            if (IsDockColumn(*record.place)) {
                columns[static_cast<size_t>(*record.place)] = dock.panel;
            } else {
                record.frontDue = dock.front;
            }
        }
        for (const Optional<PoolString>& panel : columns) {
            if (panel) {
                const size_t keeper = *FindIndex(*panel);
                if (_records[keeper].listed) {
                    TakeColumn(keeper, false);
                }
            }
        }
        ApplyPins(definition);
        ReopenDocumentPanels(catalog, preset);
        if (definition.chat) {
            _chatShown = *definition.chat;
        } else if (preset == WorkspaceId(EditorWorkspace::Chat)) {
            _chatShown = true;
        }
        // The sizes of the engine's workspaces stay the person's; a size of 0 is one the app's does not say
        if (catalog.IsDeclared(preset)) {
            if (definition.leftWidth > 0.0f) {
                SetLeftWidth(definition.leftWidth);
            }
            if (definition.rightWidth > 0.0f) {
                SetChatWidth(definition.rightWidth);
            }
            if (definition.centerBottomHeight > 0.0f) {
                SetBottomHeight(definition.centerBottomHeight);
            }
            if (definition.rightBottomHeight > 0.0f) {
                SetRightBottomHeight(definition.rightBottomHeight);
            }
        }
        _preset = preset.name;
        _startDue = false;
        _changed = true;
        RebuildRail();
    }

    void PanelShellModel::ApplyPins(const ReadyWorkspace& definition) {
        if (definition.pins) {
            _wholePins = true;
            for (Record& record : _records) {
                record.pin.reset();
            }
            uint32_t order = 0;
            for (const PoolString id : *definition.pins) {
                Obtain(id).appPin = ++order;
            }
        }
        for (const WorkspaceDock& dock : definition.docks) {
            if (dock.open || dock.panel == EditorPanelIds::kViewport) {
                continue;
            }
            Record& record = Obtain(dock.panel);
            // The person's unpin would leave the closed panel with no tab
            if (record.pin == Optional<uint32_t>(0)) {
                record.pin.reset();
            }
            if (PinOf(record) == 0) {
                record.appPin = LastPin() + 1;
            }
        }
    }

    void PanelShellModel::ReopenDocumentPanels(const WorkspaceCatalog& catalog, WorkspaceId preset) {
        const WorkspaceId left(_preset);
        if (_preset.Empty() || !catalog.IsDeclared(left) || catalog.IsDeclared(preset)) {
            return;
        }
        Array<bool, EnumUtils<PanelPlace>::Count()> held = {};  // by a place: a panel is open there
        for (const Record& record : _records) {
            if (record.listed && record.open.value_or(false)) {
                held[static_cast<size_t>(PlaceOf(record))] = true;
            }
        }
        // The engine's workspaces list no document panel, so one the app's workspace closed would stay closed with nobody having closed it
        const WorkspaceState closed = catalog.MakeReadyState(left);
        for (const PoolString panel : catalog.GetNamedPanels()) {
            const auto found = closed.open.find(panel);
            if (found == closed.open.end() || found->second || !catalog.IsDocumentPanel(panel)) {
                continue;
            }
            Record& record = Obtain(panel);
            if (const PanelPlace place = PlaceOf(record); IsDockColumn(place)) {
                if (held[static_cast<size_t>(place)]) {
                    continue;
                }
                held[static_cast<size_t>(place)] = true;
            }
            StoreOpen(record, true);
            record.follows = false;
        }
    }

    void PanelShellModel::ResetToStart(const WorkspaceCatalog& catalog) {
        for (Record& record : _records) {
            record.place.reset();
            record.pin.reset();
        }
        _leftWidth = kDockLeftWidth;
        _bottomHeight = kDockBottomHeight;
        _chatWidth = kDockSideWidth;
        _rightBottomHeight = kDockRightBottomHeight;
        // The ready state closes the docked panels only
        for (Record& record : _records) {
            if (record.listed && record.byCommand) {
                StoreOpen(record, false);
                record.follows = false;
            }
        }
        ApplyPreset(catalog, EditorWorkspace::Chat);
        _preset = PoolString();
    }

    void PanelShellModel::SetChatShown(bool shown) {
        _changed = _changed || _chatShown != shown;
        _chatShown = shown;
    }

    void PanelShellModel::SetLeftWidth(float share) {
        SetSize(_leftWidth, share);
    }

    void PanelShellModel::SetBottomHeight(float share) {
        SetSize(_bottomHeight, share);
    }

    void PanelShellModel::SetChatWidth(float share) {
        SetSize(_chatWidth, share);
    }

    void PanelShellModel::SetRightBottomHeight(float share) {
        SetSize(_rightBottomHeight, share);
    }

    Optional<size_t> PanelShellModel::FindIndex(PoolString id) const {
        for (size_t i = 0; i < _records.size(); ++i) {
            if (_records[i].id == id) {
                return i;
            }
        }
        return std::nullopt;
    }

    const PanelShellModel::Record* PanelShellModel::Find(PoolString id) const {
        const Optional<size_t> index = FindIndex(id);
        return index ? &_records[*index] : nullptr;
    }

    PanelShellModel::Record& PanelShellModel::Obtain(PoolString id) {
        if (const Optional<size_t> index = FindIndex(id)) {
            return _records[*index];
        }
        Record& record = _records.emplace_back();
        record.id = id;
        return record;
    }

    PanelPlace PanelShellModel::PlaceOf(const Record& record) {
        return record.place.value_or(record.defaultPlace);
    }

    uint32_t PanelShellModel::PinOf(const Record& record) const {
        return record.pin.value_or(LowerPinOf(record));
    }

    uint32_t PanelShellModel::LowerPinOf(const Record& record) const {
        return record.appPin.value_or(_wholePins ? 0 : record.defaultPin);
    }

    uint32_t PanelShellModel::LastPin() const {
        uint32_t last = 0;
        for (const Record& record : _records) {
            // Also the order an unpinned panel would take back, which stays free
            last = eastl::max(last, eastl::max(PinOf(record), LowerPinOf(record)));
        }
        return last;
    }

    void PanelShellModel::StoreOpen(Record& record, bool open, bool fromScreen) {
        const auto found = eastl::find(_order.begin(), _order.end(), record.id);
        if (open && found == _order.end()) {
            _order.push_back(record.id);
            _railDue = true;
        } else if (!open && found != _order.end()) {
            _order.erase(found);
            _railDue = true;
        }
        if (record.open != open) {
            record.openUnchosen = fromScreen && !record.open.has_value();
            _changed = _changed || record.open.has_value();
            record.open = open;
        } else if (!fromScreen) {
            record.openUnchosen = false;
        }
    }

    void PanelShellModel::TakeColumn(size_t keeper, bool onScreen) {
        const PanelPlace column = PlaceOf(_records[keeper]);
        for (size_t i = 0; i < _records.size(); ++i) {
            Record& record = _records[i];
            if (i == keeper || !record.listed || !record.open.value_or(false) || PlaceOf(record) != column) {
                continue;
            }
            StoreOpen(record, false);
            if (onScreen) {
                record.shown = false;
            } else {
                record.follows = false;
            }
        }
    }

    void PanelShellModel::SetSize(float& size, float share) {
        const float clamped = eastl::clamp(share, kMinDockShare, kMaxDockShare);
        _changed = _changed || size != clamped;
        size = clamped;
    }

    void PanelShellModel::RebuildRail() {
        _railDue = false;
        _rail.clear();
        for (const Record& record : _records) {
            if (record.listed && PinOf(record) != 0) {
                // Two panels of one pin go by their ids, which no run changes
                const auto after = eastl::find_if(_rail.begin(), _rail.end(), [this, &record](PoolString id) {
                    const uint32_t pin = PinOf(*Find(id));
                    return pin > PinOf(record) || (pin == PinOf(record) && id.ToStringView() > record.id.ToStringView());
                });
                _rail.insert(after, record.id);
            }
        }
        _pinnedCount = _rail.size();
        for (const PoolString& id : _order) {
            const Record* const record = Find(id);
            if (record != nullptr && record->listed && PinOf(*record) == 0) {
                _rail.push_back(id);
            }
        }
    }

}  // namespace BECore
