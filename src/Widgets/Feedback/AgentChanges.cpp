#include "AgentChanges.h"

#include <BECore/Config/XmlDocument.h>
#include <BECore/Control/ControlClient.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/Math/NumberUtils.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/SceneNodePath.h>
#include <BECore/Widgets/ContentDocuments.h>
#include <EASTL/algorithm.h>
#include <EASTL/sort.h>
#include <Widgets/Feedback/TouchHighlights.h>
#include <Widgets/RemoteEditor/RemoteSessionRegistry.h>

namespace BECore {

    namespace {

        /// Whether @p row is of the component that @p thing names
        bool IsOfThing(const AgentChangeRow& row, const EditDescription& thing) {
            // componentIndex holds the place among all components until the rows are done
            return row.node == thing.node && row.component == thing.component && row.componentIndex == thing.componentPlace;
        }

        void AddWrites(Vector<AgentChangeRow>& rows, const EditDescription& description, const String& label) {
            for (const EditDescription::Change& change : description.changes) {
                auto* row = eastl::find_if(rows.begin(), rows.end(), [&](const AgentChangeRow& known) {
                    return known.action == EditAction::Write && !known.listMoved && IsOfThing(known, description) && known.field == change.path;
                });
                if (row == rows.end()) {
                    row = &rows.emplace_back();
                    row->node = description.node;
                    row->component = description.component;
                    row->componentIndex = static_cast<uint32_t>(description.componentPlace);
                    row->field = change.path;
                    row->before.assign(change.before.data(), change.before.size());
                    row->hasValues = true;
                }
                row->after.assign(change.after.data(), change.after.size());
                row->label = label;
            }
        }

        /// What @p node holds, on one line: the value of a lone attribute, else `name=value` of each attribute and `name(...)` of each child
        void AppendReadable(String& into, XmlNode node) {
            const pugi::xml_node element = node.GetPugiNode();
            const pugi::xml_attribute first = element.first_attribute();
            const XmlNode::ChildrenRange children = node.Children();
            const bool hasChildren = children.begin() != children.end();
            if (first && !first.next_attribute() && !hasChildren) {
                into += first.value();
                return;
            }
            if (!first && hasChildren) {
                XmlNode::Iterator second = children.begin();
                if (!(++second != children.end())) {
                    AppendReadable(into, *children.begin());
                    return;
                }
            }
            const size_t start = into.size();
            for (pugi::xml_attribute attribute = first; attribute; attribute = attribute.next_attribute()) {
                into.append(into.size() > start ? " " : "").append(attribute.name()).append("=").append(attribute.value());
            }
            for (const XmlNode child : children) {
                into.append(into.size() > start ? " " : "").append(child.Name().data(), child.Name().size()).append("(");
                AppendReadable(into, child);
                into.append(")");
            }
            into += element.child_value();
        }

        /// Turns the file form of a field, a document of its own, into what a person reads, cut as every described value is
        void MakeReadable(String& value, bool& cut) {
            XmlDocument document;
            if (!document.LoadFromString(value)) {
                return;
            }
            String text;
            AppendReadable(text, document.GetRoot());
            if (text.empty()) {
                text = "\"\"";
            }
            const StringView kept = CutDescribedText(text, kMaxDescribedValueBytes, cut);
            value.assign(kept.data(), kept.size());
        }

        /// Moves the places of the known rows of a node along with a component of it that came, went or moved, so that a later write joins the rows of
        /// its own component. The rows of a removed one stay: it has no place left
        void ShiftPlaces(Vector<AgentChangeRow>& rows, const EditDescription& description) {
            if (description.component.empty() || !description.changes.empty() || description.action == EditAction::Write) {
                return;  // a node, a field or a list element moves no component
            }
            const size_t to = description.componentPlace;
            const size_t from = description.componentFrom;
            for (AgentChangeRow& row : rows) {
                if (row.node != description.node || row.component.empty() || (row.action == EditAction::Remove && row.field.empty())) {
                    continue;
                }
                const size_t at = row.componentIndex;
                if (description.action == EditAction::Add && at >= to) {
                    ++row.componentIndex;
                } else if (description.action == EditAction::Remove && at > to) {
                    --row.componentIndex;
                } else if (description.action == EditAction::Move) {
                    if (at == from) {
                        row.componentIndex = static_cast<uint32_t>(to);
                    } else if (from < at && at <= to) {
                        --row.componentIndex;
                    } else if (to <= at && at < from) {
                        ++row.componentIndex;
                    }
                }
            }
        }

        /// Drops what a removed node took with it: every row of a node below it that came in the run, and of the others what only a node still there
        /// could show. @p cameWithIt says the removed node itself came in the run, so all below it did that was not moved there
        void DropBelow(Vector<AgentChangeRow>& rows, const Vector<uint64_t>& below, bool cameWithIt) {
            const auto isNodeRow = [](const AgentChangeRow& row, EditAction action) { return row.action == action && row.component.empty() && row.field.empty(); };
            const auto holds = [](const Vector<uint64_t>& ids, uint64_t id) { return eastl::find(ids.begin(), ids.end(), id) != ids.end(); };
            Vector<uint64_t> added;
            Vector<uint64_t> moved;
            for (const AgentChangeRow& row : rows) {
                if (isNodeRow(row, EditAction::Add)) {
                    added.push_back(row.node);
                } else if (isNodeRow(row, EditAction::Move)) {
                    moved.push_back(row.node);
                }
            }
            rows.erase(eastl::remove_if(rows.begin(), rows.end(),
                                        [&](const AgentChangeRow& row) {
                                            if (!holds(below, row.node)) {
                                                return false;
                                            }
                                            const bool cameInTheRun = holds(added, row.node) || (cameWithIt && !holds(moved, row.node));
                                            return cameInTheRun || (row.action != EditAction::Remove && !isNodeRow(row, EditAction::Move));
                                        }),
                       rows.end());
        }

        /// Marks the rows below the list that @p element, a path such as `elements[0].children[1]`, was put into or taken out of
        void CloseListRows(Vector<AgentChangeRow>& rows, const EditDescription& description, const String& element) {
            const size_t bracket = element.rfind('[');
            if (bracket == String::npos) {
                return;
            }
            const StringView list = StringView(element).substr(0, bracket + 1);
            for (AgentChangeRow& row : rows) {
                if (IsOfThing(row, description) && StringView(row.field).starts_with(list)) {
                    row.listMoved = true;
                }
            }
        }

        /// Takes a node, a component or a list element that came, went or moved into @p rows
        void AddStructure(Vector<AgentChangeRow>& rows, const EditDescription& description, const String& label) {
            const String field = description.changes.empty() ? String{} : description.changes.front().path;
            // A list element is named by its place, which says nothing about which element an earlier row meant: its rows are all kept
            CloseListRows(rows, description, field);
            if (field.empty()) {
                const bool isNode = description.component.empty();
                // An added one takes a place others move from, a moved one is looked for where it is now; a removed one's rows go first
                if (description.action != EditAction::Remove) {
                    ShiftPlaces(rows, description);
                }
                const auto ofThing = [&](const AgentChangeRow& row) { return isNode ? row.node == description.node : IsOfThing(row, description); };
                const auto had = [&](EditAction action) {
                    return eastl::any_of(rows.begin(), rows.end(),
                                         [&](const AgentChangeRow& row) { return row.action == action && row.field.empty() && row.component == description.component && ofThing(row); });
                };
                if (description.action == EditAction::Move && had(EditAction::Move)) {
                    return;
                }
                if (description.action == EditAction::Remove) {
                    const bool cameInTheRun = had(EditAction::Add);
                    // What is gone has no fields left to show, and what came and went in one run is no change. An earlier removal is of another
                    // component, whose place this one has taken
                    rows.erase(eastl::remove_if(rows.begin(), rows.end(), [&](const AgentChangeRow& row) { return row.action != EditAction::Remove && ofThing(row); }), rows.end());
                    ShiftPlaces(rows, description);
                    if (isNode) {
                        DropBelow(rows, description.below, cameInTheRun);
                    }
                    if (cameInTheRun) {
                        return;
                    }
                }
            }
            AgentChangeRow& row = rows.emplace_back();
            row.node = description.node;
            row.action = description.action;
            row.component = description.component;
            row.componentIndex = static_cast<uint32_t>(description.componentPlace);
            row.field = field;
            row.label = label;
        }

        /// Puts the paths of the nodes and the place of each component among its class into @p rows; @p names are those of nodes that came or went
        void Resolve(Vector<AgentChangeRow>& rows, Scene* scene, const Vector<Pair<uint64_t, StringView>>& names) {
            const SceneNode* node = nullptr;
            uint64_t found = 0;
            for (AgentChangeRow& row : rows) {
                if (scene != nullptr && row.node != found) {
                    found = row.node;
                    node = FindNodeByRuntimeId(scene->GetRootNode(), row.node);
                }
                const size_t place = eastl::exchange(row.componentIndex, 0U);
                if (node != nullptr) {
                    AppendSceneNodePath(row.nodePath, *node);
                    if (!row.component.empty() && place < node->GetComponents().size() && node->GetComponents()[place]->GetTypeMeta().typeName == row.component) {
                        row.componentIndex = ComponentOrdinalOf(*node, *node->GetComponents()[place]);
                    }
                } else if (scene != nullptr) {
                    const auto name = eastl::find_if(names.begin(), names.end(), [&](const Pair<uint64_t, StringView>& known) { return known.first == row.node; });
                    if (name != names.end()) {
                        row.nodePath.assign(name->second.data(), name->second.size());
                    }
                }
            }
        }

        /// Drops the rows of values that the run wrote back
        void DropWrittenBack(Vector<AgentChangeRow>& rows) {
            rows.erase(eastl::remove_if(rows.begin(), rows.end(), [](const AgentChangeRow& row) { return row.hasValues && !row.cut && row.before == row.after; }), rows.end());
        }

        void ReadFlags(const EditStep& step, AgentChangeGroup& group) {
            group.mixed = group.mixed || step.mixed;
            group.saved = group.saved || step.savedWhileOpen;
        }

        void ReadRows(const CommandHistory& steps, Scene* scene, AgentChangeGroup& group) {
            Vector<Pair<uint64_t, StringView>> names;
            for (size_t index = group.firstStep; index < group.firstStep + group.stepCount; ++index) {
                const EditStep& step = steps.GetStep(index);
                ReadFlags(step, group);
                for (const UniquePtr<IEditCommand>& command : step.commands) {
                    EditDescription description;
                    command->Describe(description);
                    if (description.node == 0) {
                        continue;  // the journal's and the node ids' commands go with an edit and are none
                    }
                    if (!description.name.empty()) {
                        names.push_back({description.node, description.name});
                    }
                    if (description.action == EditAction::Write) {
                        AddWrites(group.rows, description, step.label);
                    } else {
                        AddStructure(group.rows, description, step.label);
                    }
                }
            }
            DropWrittenBack(group.rows);
            // Only now: two values that differ may read the same once cut
            for (AgentChangeRow& row : group.rows) {
                if (row.hasValues) {
                    MakeReadable(row.before, row.cut);
                    MakeReadable(row.after, row.cut);
                }
            }
            Resolve(group.rows, scene, names);
        }

        /// The row a step of a document stands for, from what the client's write named
        AgentChangeRow MakeDocumentRow(const EditStep& step) {
            AgentChangeRow row;
            row.label = step.label;
            if (step.write) {
                row.action = step.write->action;
                row.field = step.write->address;
                row.before = step.write->before;
                row.after = step.write->after;
                row.hasValues = step.write->hasValues;
                row.cut = step.write->cut;
            }
            return row;
        }

        /// Takes the later write @p newer of the address of @p row into it
        void JoinWrite(AgentChangeRow& row, AgentChangeRow&& newer) {
            row.label = eastl::move(newer.label);
            row.hasValues = row.hasValues && newer.hasValues;
            row.cut = row.cut || newer.cut;
            if (row.hasValues) {
                row.after = eastl::move(newer.after);
            } else {
                row.before.clear();
                row.after.clear();
            }
        }

        void ReadDocumentRows(const CommandHistory& steps, AgentChangeGroup& group) {
            // Ahead of it are the rows of before a list grew or shrank: an address of then may mean another element now
            size_t joinFrom = 0;
            for (size_t index = group.firstStep; index < group.firstStep + group.stepCount; ++index) {
                const EditStep& step = steps.GetStep(index);
                ReadFlags(step, group);
                AgentChangeRow row = MakeDocumentRow(step);
                if (row.action == EditAction::Write && !row.field.empty()) {
                    auto* const known =
                        eastl::find_if(group.rows.begin() + joinFrom, group.rows.end(), [&row](const AgentChangeRow& other) { return other.action == EditAction::Write && other.field == row.field; });
                    if (known != group.rows.end()) {
                        JoinWrite(*known, eastl::move(row));
                        continue;
                    }
                }
                const bool listChanged = row.action != EditAction::Write;
                group.rows.push_back(eastl::move(row));
                if (listChanged) {
                    joinFrom = group.rows.size();
                }
            }
            DropWrittenBack(group.rows);
        }

        /// Whether @p steps holds the last step of the card, applied or not
        bool HoldsCard(const CommandHistory& steps, const AgentChangeGroup& group) {
            for (size_t i = steps.GetStepCount(); i > 0; --i) {
                if (steps.GetStep(i - 1).serial == group.id.last) {
                    return true;
                }
            }
            return false;
        }

        /// Puts @p newer ahead of @p list, the newest first, and cuts the oldest over the cap
        template <typename T>
        void PutAhead(Vector<T>& list, Vector<T>& newer) {
            for (T& older : list) {
                newer.push_back(eastl::move(older));
            }
            list = eastl::move(newer);
            if (list.size() > kMaxKeptChanges) {
                list.erase(list.begin() + kMaxKeptChanges, list.end());
            }
        }

        /// Calls @p take with a card, its rows not read yet, and its end for every run of consecutive applied, not kept steps of one agent, the newest first
        template <typename TTake>
        void ForEachAgentRun(const CommandHistory& steps, const TTake& take) {
            const Optional<size_t> saved = steps.GetSavedPosition();
            const auto isPending = [](const EditStep& step) { return !step.kept && IsAgentAuthor(step.author); };
            for (size_t end = steps.GetPosition(); end > 0;) {
                const EditStep& last = steps.GetStep(end - 1);
                if (!isPending(last)) {
                    --end;
                    continue;
                }
                size_t first = end - 1;
                while (first > 0 && isPending(steps.GetStep(first - 1)) && steps.GetStep(first - 1).author == last.author) {
                    --first;
                }
                AgentChangeGroup group;
                group.id = {steps.GetStep(first).serial, last.serial};
                group.author = last.author;
                group.firstStep = first;
                group.stepCount = end - first;
                group.saved = saved && *saved > first;
                take(group, end);
                end = first;
            }
        }

        /// Puts @p group into @p groups unless the run left nothing
        void AddCard(Vector<AgentChangeGroup>& groups, AgentChangeGroup& group) {
            if (!group.rows.empty()) {
                CollapseAgentChanges({group.rows.data(), group.rows.size()}, group.lines);
                groups.push_back(eastl::move(group));
            }
        }

        /// One line per set of rows that @p isSame puts together, in the order of their first rows
        template <typename TSame>
        Vector<AgentChangeLine> LinesBy(Span<const AgentChangeRow> rows, AgentChangeLineKind kind, const TSame& isSame) {
            Vector<AgentChangeLine> lines;
            for (size_t i = 0; i < rows.size(); ++i) {
                auto* const line = eastl::find_if(lines.begin(), lines.end(), [&](const AgentChangeLine& known) { return isSame(rows[known.row], rows[i]); });
                if (line == lines.end()) {
                    lines.push_back({AgentChangeLineKind::Row, i, 1, 1});
                    continue;
                }
                line->kind = kind;
                ++line->rows;
                const bool seen = eastl::any_of(rows.begin() + line->row, rows.begin() + i, [&](const AgentChangeRow& other) { return other.node == rows[i].node && isSame(rows[line->row], other); });
                if (!seen) {
                    ++line->nodes;
                }
            }
            return lines;
        }

        /// The order of the index: the file, then the node, the component and the field
        int ComparePlace(StringView pathA, const AgentChangeRow& a, StringView pathB, const AgentChangeRow& b) {
            if (const int order = pathA.compare(pathB); order != 0) {
                return order;
            }
            if (a.node != b.node) {
                return a.node < b.node ? -1 : 1;
            }
            if (const int order = a.component.compare(b.component); order != 0) {
                return order;
            }
            if (a.componentIndex != b.componentIndex) {
                return a.componentIndex < b.componentIndex ? -1 : 1;
            }
            if (const int order = StringView(a.field).compare(StringView(b.field)); order != 0) {
                return order;
            }
            return static_cast<int>(a.action) - static_cast<int>(b.action);
        }

        void DismissMarks(const AgentChangeGroup& group) {
            TouchHighlights& highlights = TouchHighlights::GetInstance();
            for (const AgentChangeRow& row : group.rows) {
                if (row.component.empty()) {
                    continue;
                }
                if (row.field.empty()) {
                    highlights.DismissComponent(row.node, row.component, row.componentIndex);
                } else {
                    highlights.Dismiss(row.node, row.component, AgentTopField(row.field), row.componentIndex);
                }
            }
        }

    }  // namespace

    StringView AgentTopField(StringView path) {
        return path.substr(0, path.find_first_of(".["));
    }

    void CollapseAgentChanges(Span<const AgentChangeRow> rows, Vector<AgentChangeLine>& lines) {
        lines.clear();
        if (rows.size() <= kMaxAgentChangeLines) {
            for (size_t i = 0; i < rows.size(); ++i) {
                lines.push_back({AgentChangeLineKind::Row, i, 1, 1});
            }
            return;
        }
        lines = LinesBy(rows, AgentChangeLineKind::Field, [](const AgentChangeRow& a, const AgentChangeRow& b) { return a.action == b.action && a.component == b.component && a.field == b.field; });
        // The rows of a document have no node to put them together by
        if (lines.size() > kMaxAgentChangeLines && rows[0].node != 0) {
            Vector<AgentChangeLine> byNode = LinesBy(rows, AgentChangeLineKind::Node, [](const AgentChangeRow& a, const AgentChangeRow& b) { return a.node == b.node; });
            if (byNode.size() < lines.size()) {
                lines = eastl::move(byNode);
            }
        }
        if (lines.size() <= kMaxAgentChangeLines) {
            return;
        }
        AgentChangeLine more{AgentChangeLineKind::More, lines[kMaxAgentChangeLines - 1].row, 0, 0};
        for (size_t i = kMaxAgentChangeLines - 1; i < lines.size(); ++i) {
            more.rows += lines[i].rows;
        }
        lines.resize(kMaxAgentChangeLines - 1);
        lines.push_back(more);
    }

    StringView AgentRevertBlockText(AgentRevertBlock block) {
        switch (block) {
            case AgentRevertBlock::None:
                return {};
            case AgentRevertBlock::NewerStep:
                return "A newer step is on top of this change.";
            case AgentRevertBlock::OpenGroup:
                return "An edit group is open: Revert waits until it ends.";
            case AgentRevertBlock::RemoteAttached:
                return "A remote program is attached to the editor.";
            case AgentRevertBlock::OtherScene:
                return "This change is in another scene than the active one.";
            case AgentRevertBlock::Play:
                return "A Play is running, and its Stop takes this change back.";
        }
        return {};
    }

    void AgentChanges::Connect(AgentChangeSources sources) {
        Reset();
        _history = sources.history;
        _activeScene = eastl::move(sources.activeScene);
        _sceneFile = eastl::move(sources.sceneFile);
        _documents = sources.documents;
        _touches = sources.files;
        _autoKeep = eastl::move(sources.autoKeep);
        _setAutoKeep = eastl::move(sources.setAutoKeep);
    }

    void AgentChanges::Reset() {
        _history = nullptr;
        _activeScene = {};
        _sceneFile = {};
        _documents = nullptr;
        _touches = nullptr;
        _autoKeep = {};
        _setAutoKeep = {};
        _groups.clear();
        _files.clear();
        _keptGroups.clear();
        _keptFiles.clear();
        _marked.clear();
        _changedNodes = 0;
        _changedFiles = 0;
        _key.reset();
        ++_revision;
    }

    void AgentChanges::Update() {
        if (_history == nullptr) {
            return;
        }
        Scene* const scene = _activeScene ? _activeScene() : nullptr;
        const Key key{_history->Version(),
                      scene != nullptr ? scene->GetRootNode().GetRuntimeId() : 0,
                      _history->GetOpenGroup() != nullptr,
                      RemoteSessionRegistry::GetInstance().GetRemote() != nullptr,
                      _history->IsTrialOpen(),
                      StampDocuments(),
                      _touches != nullptr ? _touches->GetVersion() : 0};
        if (_key != key) {
            _key = key;
            Read(scene, key);
        }
        if (!_keepingWithoutAsking && (HasPending() || _changedFiles > 0) && !key.openGroup && !key.trial && IsAutoKeep()) {
            KeepWithoutAsking();
        }
    }

    void AgentChanges::KeepWithoutAsking() {
        _keepingWithoutAsking = true;
        // Read ahead: each keep reads the lists anew
        const Vector<AgentChangeGroup> cards = _groups;
        Vector<AgentChangeGroup> keptCards;
        Vector<String> cardFiles;
        const String sceneFile = _sceneFile ? _sceneFile() : String{};
        for (const AgentChangeGroup& card : cards) {
            if (Keep(card.id)) {
                keptCards.push_back(card);
                cardFiles.push_back(card.document.empty() ? sceneFile : card.path);
            }
        }
        // What is left has no card: a file made, deleted or rewritten past the histories
        Vector<AgentFileChange> keptFiles;
        for (size_t i = _touches != nullptr ? _touches->Size() : 0; i > 0; --i) {
            const ControlFileTouch& touch = _touches->At(i - 1);
            String author = touch.settled ? String{} : touch.client->GetAuthorName();
            if (touch.settled || !IsAgentAuthor(author)) {
                continue;
            }
            const bool carded = !touch.pastUndo && eastl::find(cardFiles.begin(), cardFiles.end(), touch.path) != cardFiles.end();
            const AgentFileChange file{touch.sequence, touch.path, eastl::move(author)};
            if (_touches->Settle(file.id) && !carded) {
                keptFiles.push_back(file);
            }
        }
        PutAhead(_keptGroups, keptCards);
        PutAhead(_keptFiles, keptFiles);
        Update();
        ++_revision;
        _keepingWithoutAsking = false;
    }

    void AgentChanges::PruneKept(const Key& key) {
        const auto dropped = [this, &key](const AgentChangeGroup& group) {
            if (group.document.empty()) {
                // A Play's history holds its own steps alone, and the others come back at its Stop
                return !key.trial && !HoldsCard(_history->GetSteps(), group);
            }
            ContentDocument* const document = _documents != nullptr ? _documents->Find(group.document) : nullptr;
            const CommandHistory* const steps = document != nullptr ? document->PeekSteps() : nullptr;
            return steps == nullptr || !HoldsCard(*steps, group);
        };
        _keptGroups.erase(eastl::remove_if(_keptGroups.begin(), _keptGroups.end(), dropped), _keptGroups.end());
    }

    void AgentChanges::ClearKept() {
        _keptGroups.clear();
        _keptFiles.clear();
        ++_revision;
    }

    uint64_t AgentChanges::StampDocuments() const {
        uint64_t stamp = 0;
        if (_documents == nullptr) {
            return stamp;
        }
        for (const String& id : _documents->GetClientDocuments()) {
            ContentDocument* const document = _documents->Find(id);
            const CommandHistory* const steps = document != nullptr ? document->PeekSteps() : nullptr;
            HashCombine(stamp, steps != nullptr);
            if (steps != nullptr) {
                // The serial tells apart a history made anew that stands at the same version
                const size_t applied = steps->GetPosition();
                HashCombine(stamp, steps->Version());
                HashCombine(stamp, applied > 0 ? steps->GetStep(applied - 1).serial : 0);
            }
        }
        return stamp;
    }

    void AgentChanges::Read(Scene* scene, const Key& key) {
        ++_revision;
        _groups.clear();
        _files.clear();
        ReadScene(scene, key);
        ReadDocuments(key);
        // Serials count over every history, so they say which card changed last
        eastl::sort(_groups.begin(), _groups.end(), [](const AgentChangeGroup& a, const AgentChangeGroup& b) { return a.id.last > b.id.last; });
        SettleSaves(key);
        ReadFiles();
        IndexRows();
        PruneKept(key);
    }

    void AgentChanges::SettleSaves(const Key& key) {
        if (_touches == nullptr || key.trial) {
            return;
        }
        const String sceneFile = _sceneFile ? _sceneFile() : String{};
        for (size_t i = 0; i < _touches->Size(); ++i) {
            const ControlFileTouch& touch = _touches->At(i);
            if (touch.settled || !touch.savedOnly) {
                continue;
            }
            const bool carded = eastl::any_of(_groups.begin(), _groups.end(), [&](const AgentChangeGroup& group) { return touch.path == (group.document.empty() ? sceneFile : group.path); });
            if (!carded) {
                _touches->Settle(touch.sequence);
                _key->files = _touches->GetVersion();  // read below, so it is no reason to read again
            }
        }
    }

    void AgentChanges::IndexRows() {
        _marked.clear();
        for (size_t i = _groups.size(); i > 0; --i) {
            const AgentChangeGroup& group = _groups[i - 1];
            for (const AgentChangeRow& row : group.rows) {
                _marked.push_back({group.path, &row, _marked.size()});
            }
        }
        // By age within a place, so that unique() keeps the row of the oldest card
        eastl::sort(_marked.begin(), _marked.end(), [](const Marked& a, const Marked& b) {
            const int order = ComparePlace(a.path, *a.row, b.path, *b.row);
            return order != 0 ? order < 0 : a.age < b.age;
        });
        _marked.erase(eastl::unique(_marked.begin(), _marked.end(), [](const Marked& a, const Marked& b) { return ComparePlace(a.path, *a.row, b.path, *b.row) == 0; }), _marked.end());

        // The scene's rows stand first, the rows of one node together
        _changedNodes = 0;
        uint64_t counted = 0;
        for (const Marked& marked : _marked) {
            if (marked.path.empty() && marked.row->node != counted) {
                counted = marked.row->node;
                ++_changedNodes;
            }
        }
    }

    bool AgentChanges::HasNodeChanges() const {
        return eastl::any_of(_marked.begin(), _marked.end(), [](const Marked& marked) { return marked.row->node != 0; });
    }

    bool AgentChanges::HasNodeChange(uint64_t node) const {
        // The scene's rows have no path and stand first, by node
        const auto* const found = eastl::lower_bound(_marked.begin(), _marked.end(), node, [](const Marked& marked, uint64_t id) { return marked.path.empty() && marked.row->node < id; });
        return node != 0 && found != _marked.end() && found->path.empty() && found->row->node == node;
    }

    void AgentChanges::ForEachFieldChange(uint64_t node, StringView component, uint32_t index, FunctionRef<void(const AgentChangeRow& row)> visit) const {
        const AgentChangeRow first{.node = node, .component = component, .componentIndex = index};
        const auto* marked =
            eastl::lower_bound(_marked.begin(), _marked.end(), first, [](const Marked& known, const AgentChangeRow& row) { return ComparePlace(known.path, *known.row, {}, row) < 0; });
        for (; node != 0 && marked != _marked.end() && marked->path.empty(); ++marked) {
            const AgentChangeRow& row = *marked->row;
            if (row.node != node || row.component != component || row.componentIndex != index) {
                return;
            }
            if (row.action == EditAction::Write) {
                visit(row);
            }
        }
    }

    void AgentChanges::ForEachFileChange(StringView path, FunctionRef<void(const AgentChangeRow& row)> visit) const {
        if (path.empty()) {
            return;
        }
        const auto* marked = eastl::lower_bound(_marked.begin(), _marked.end(), path, [](const Marked& known, StringView file) { return known.path.compare(file) < 0; });
        for (; marked != _marked.end() && marked->path == path; ++marked) {
            visit(*marked->row);
        }
    }

    void AgentChanges::ReadScene(Scene* scene, const Key& key) {
        const CommandHistory& steps = _history->GetSteps();
        const bool bound = scene != nullptr && _history->IsBoundTo(*scene);
        ForEachAgentRun(steps, [&](AgentChangeGroup& group, size_t end) {
            if (key.remote) {
                group.block = AgentRevertBlock::RemoteAttached;
            } else if (!bound) {
                group.block = AgentRevertBlock::OtherScene;
            } else if (key.trial) {
                group.block = AgentRevertBlock::Play;
            } else if (key.openGroup) {
                group.block = AgentRevertBlock::OpenGroup;
            } else if (end != steps.GetPosition()) {
                group.block = AgentRevertBlock::NewerStep;
            }
            ReadRows(steps, bound ? scene : nullptr, group);
            AddCard(_groups, group);
        });
    }

    void AgentChanges::ReadDocuments(const Key& key) {
        if (_documents == nullptr) {
            return;
        }
        for (const String& id : _documents->GetClientDocuments()) {
            ContentDocument* const document = _documents->Find(id);
            const CommandHistory* const steps = document != nullptr ? document->PeekSteps() : nullptr;
            if (steps == nullptr) {
                continue;
            }
            const EditorDocumentState state = document->GetInfo();
            ForEachAgentRun(*steps, [&](AgentChangeGroup& group, size_t end) {
                group.document = id;
                group.path = state.path;
                if (key.remote) {
                    group.block = AgentRevertBlock::RemoteAttached;
                } else if (end != steps->GetPosition()) {
                    group.block = AgentRevertBlock::NewerStep;
                }
                ReadDocumentRows(*steps, group);
                AddCard(_groups, group);
            });
        }
    }

    void AgentChanges::ReadFiles() {
        _changedFiles = 0;
        if (_touches == nullptr) {
            return;
        }
        for (size_t i = _touches->Size(); i > 0; --i) {
            const ControlFileTouch& touch = _touches->At(i - 1);
            if (touch.settled) {
                continue;
            }
            String author = touch.client->GetAuthorName();
            if (!IsAgentAuthor(author)) {
                continue;
            }
            ++_changedFiles;
            if (touch.pastUndo) {
                _files.push_back({touch.sequence, touch.path, eastl::move(author)});
            }
        }
    }

    const AgentChangeGroup* AgentChanges::Find(AgentChangeId id) const {
        const auto* const group = eastl::find_if(_groups.begin(), _groups.end(), [id](const AgentChangeGroup& known) { return known.id == id; });
        return group != _groups.end() ? group : nullptr;
    }

    bool AgentChanges::Keep(AgentChangeId id) {
        Update();
        const AgentChangeGroup* const group = Find(id);
        if (group == nullptr) {
            return false;
        }
        DismissMarks(*group);
        // The card is gone with the next reading
        const String path = group->path;
        // In a Play the earlier cards of the scene are set aside, so none left says nothing about them
        const bool inPlay = group->block == AgentRevertBlock::Play;
        if (group->document.empty()) {
            _history->MarkKept(group->firstStep, group->stepCount);
        } else {
            // The card was read just now, so its document is open and has the history
            _documents->Find(group->document)->PeekSteps()->MarkKept(group->firstStep, group->stepCount);
        }
        if (!inPlay) {
            SettleDecidedFile(path);
        }
        return true;
    }

    void AgentChanges::SettleDecidedFile(const String& path) {
        Update();
        if (_touches == nullptr || eastl::any_of(_groups.begin(), _groups.end(), [&path](const AgentChangeGroup& group) { return group.path == path; })) {
            return;
        }
        const String file = path.empty() && _sceneFile ? _sceneFile() : path;
        for (size_t i = 0; i < _touches->Size(); ++i) {
            const ControlFileTouch& touch = _touches->At(i);
            // A file that was made, rewritten or deleted has a row of its own to keep
            if (touch.path == file && !touch.settled && !touch.pastUndo) {
                _touches->Settle(touch.sequence);
                return;
            }
        }
    }

    bool AgentChanges::KeepFile(uint64_t id) {
        Update();
        const bool listed = eastl::any_of(_files.begin(), _files.end(), [id](const AgentFileChange& file) { return file.id == id; });
        return listed && _touches->Settle(id);
    }

    size_t AgentChanges::KeepAll() {
        Update();
        // Each is tried once, so one that is not taken cannot hold the loop. The ids are read ahead: a keep reads the lists anew
        Vector<AgentChangeId> cards;
        cards.reserve(_groups.size());
        for (const AgentChangeGroup& group : _groups) {
            cards.push_back(group.id);
        }
        Vector<uint64_t> files;
        files.reserve(_files.size());
        for (const AgentFileChange& file : _files) {
            files.push_back(file.id);
        }
        size_t kept = 0;
        for (const AgentChangeId card : cards) {
            kept += Keep(card) ? 1 : 0;
        }
        for (const uint64_t file : files) {
            kept += KeepFile(file) ? 1 : 0;
        }
        return kept;
    }

    AgentSettleResult AgentChanges::Revert(AgentChangeId id) {
        Update();
        const AgentChangeGroup* const group = Find(id);
        if (group == nullptr) {
            return AgentSettleResult::Stale;
        }
        if (group->block != AgentRevertBlock::None) {
            return AgentSettleResult::Blocked;
        }
        DismissMarks(*group);
        const String path = group->path;
        bool done = false;
        if (group->document.empty()) {
            // A card with no block has a bound scene, no open group and steps to go down
            done = _history->JumpTo(*_activeScene(), group->firstStep) != EditResult::NothingToDo;
        } else {
            // A file that changed since drops the steps here, and one that is gone refuses
            const std::expected<EditResult, ControlError> result = _documents->Find(group->document)->JumpTo(group->firstStep);
            done = result && *result != EditResult::NothingToDo;
        }
        if (!done) {
            return AgentSettleResult::Failed;
        }
        SettleDecidedFile(path);
        return AgentSettleResult::Done;
    }

}  // namespace BECore
