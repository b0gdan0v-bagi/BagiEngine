#include "SceneEditHistory.h"

#include <BECore/Edit/DrawWriteLedger.h>
#include <BECore/Edit/EditInternal.h>
#include <BECore/Edit/FieldTextMerge.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/Edit/SceneEditCommands.h>
#include <BECore/Edit/SceneEditEvents.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/BinarySerializer.h>
#include <BECore/Reflection/IDeserializer.h>
#include <BECore/Reflection/ReaderLimits.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNodeFiles.h>
#include <BECore/Scene/SceneNodeInstance.h>
#include <BECore/Scene/SceneReferences.h>
#include <BECore/UI/UICanvasComponent.h>
#include <EASTL/algorithm.h>
#include <Events/SceneEvents.h>

namespace BECore {

    namespace {

        bool Holds(const Vector<uint64_t>& roots, uint64_t root) {
            return eastl::find(roots.begin(), roots.end(), root) != roots.end();
        }

        /// False when @p roots held it already
        bool AddOnce(Vector<uint64_t>& roots, uint64_t root) {
            if (Holds(roots, root)) {
                return false;
            }
            roots.push_back(root);
            return true;
        }

        /// False when @p roots did not hold it
        bool Take(Vector<uint64_t>& roots, uint64_t root) {
            const auto found = eastl::find(roots.begin(), roots.end(), root);
            if (found == roots.end()) {
                return false;
            }
            roots.erase(found);
            return true;
        }

        /// The root counts too
        bool IsInScene(Scene& scene, const SceneNode& node) {
            return &node == &scene.GetRootNode() || node.IsDescendantOf(scene.GetRootNode());
        }

        /// In the tree and not the root: what can be removed, moved or renamed
        bool IsBelowRoot(Scene& scene, const SceneNode& node) {
            return node.IsDescendantOf(scene.GetRootNode());
        }

        /// No file holds a component of the root, so while the scenes are edited it takes none; a Stop takes back what a Play gives it
        bool TakesComponent(Scene& scene, const SceneNode& node) {
            return CoreManager::GetPlaySession().IsEditing() ? IsBelowRoot(scene, node) : IsInScene(scene, node);
        }

        /// The rect of one canvas element at both ends of a run of steps
        struct RectChange {
            ComponentAddress component;
            const UIElementPath* path = nullptr;
            PoolString firstName;
            PoolString lastName;
            UIRectSpec first;
            UIRectSpec last;
            bool touched = false;  ///< a step of the run changed the rect, whatever the ends say
        };

        /// Follows the element through @p command: by its component, its path and the name the step before left it with
        void FollowRects(const ComponentEditCommand& command, Vector<RectChange>& changes) {
            const ComponentAddress& address = command.GetAddress();
            for (const EditedElement& element : command.GetEdit().elements) {
                auto change = eastl::find_if(changes.begin(), changes.end(), [&](const RectChange& known) {
                    // Not by the index: a step between the two may have added or removed a component ahead of the canvas
                    return known.component.node == address.node && known.component.type == address.type && *known.path == element.path && known.lastName == element.nameBefore;
                });
                if (change == changes.end()) {
                    changes.push_back({address, &element.path, element.nameBefore, element.nameBefore, element.rectBefore, element.rectBefore, false});
                    change = changes.end() - 1;
                }
                change->lastName = element.nameAfter;
                change->last = element.rectAfter;
                change->touched = change->touched || !(element.rectBefore == element.rectAfter);
            }
        }

        UIElement* FindElementOf(Scene& scene, const RectChange& change, PoolString name) {
            const SceneNode* const node = FindNodeByRuntimeId(scene.GetRootNode(), change.component.node);
            if (node == nullptr) {
                return nullptr;
            }
            const IntrusivePtr<IComponent> component = node->GetComponent(change.component.type);
            UICanvasComponent* const canvas = component ? component->Cast<UICanvasComponent>() : nullptr;
            UIElement* const element = canvas != nullptr ? FindElementAt(canvas->GetRoot(), *change.path) : nullptr;
            return element != nullptr && CoreManager::GetDrawWriteLedger().IsNamed(*component, *element, name) ? element : nullptr;
        }

        /**
         * Adds to @p out the elements whose rect the steps [@p from, @p to) change; the scene is at @p to when @p sceneAtEnd, else at @p from.
         * @p onlyDiffering leaves out a rect that is the same at both ends
         */
        void CollectRects(Scene& scene, const CommandHistory& steps, size_t from, size_t to, bool sceneAtEnd, bool onlyDiffering, Vector<IntrusivePtr<UIElement>>& out) {
            Vector<RectChange> changes;
            for (size_t i = from; i < to; ++i) {
                for (const UniquePtr<IEditCommand>& command : steps.GetStep(i).commands) {
                    if (const auto* const edit = dynamic_cast<const ComponentEditCommand*>(command.get())) {
                        FollowRects(*edit, changes);
                    }
                }
            }
            for (const RectChange& change : changes) {
                if (onlyDiffering ? change.first == change.last : !change.touched) {
                    continue;
                }
                const IntrusivePtr<UIElement> element(FindElementOf(scene, change, sceneAtEnd ? change.lastName : change.firstName));
                if (element && eastl::find(out.begin(), out.end(), element) == out.end()) {
                    out.push_back(element);
                }
            }
        }

        /// The record of the removal of a component of a class that allows several, the one of @p identity; @p pending as EditJournal::RemovalOrdinal() takes it
        EditKey RemovalKey(const EditJournal& journal, const Vector<EditKey>& pending, uint64_t node, StringView type, PoolString identity) {
            return EditKey::OfComponentRemoved(node, type, identity, journal.RemovalOrdinal(node, type, identity, pending));
        }

        /// The identity in @p text, the saved form of the field that holds it
        PoolString IdentityInText(StringView text) {
            pugi::xml_document saved;
            saved.load_buffer(text.data(), text.size());
            return PoolString::Intern(saved.document_element().attribute(kSeveralIdentityAttribute.data()).value());
        }

        /// Adds to @p keys those of the fields @p edit changed in @p component, as @p journal stands
        void KeysOfEdit(Vector<EditKey>& keys, const EditJournal& journal, IComponent& component, const ComponentEdit& edit) {
            const SceneNode& node = component.GetNode();
            const StringView type = component.GetTypeMeta().typeName;
            const uint32_t ordinal = ComponentOrdinalOf(node, component);
            UICanvasComponent* const canvas = component.Cast<UICanvasComponent>();
            for (const EditedField& field : edit.fields) {
                // Another identity is another component to the node file: the old one left, this one came
                if (component.AllowsSeveral() && !field.element && field.part.empty() && StringView(field.field->name) == kSeveralIdentityAttribute) {
                    keys.push_back(RemovalKey(journal, keys, node.GetRuntimeId(), type, IdentityInText({field.before.data(), field.before.size()})));
                    keys.push_back(EditKey::OfComponent(node.GetRuntimeId(), type, ordinal));
                }
                EditKey key{node.GetRuntimeId(), type, ordinal, {}, field.part, field.field->name};
                if (field.element) {
                    if (canvas == nullptr) {
                        continue;
                    }
                    const UIElement* element = &canvas->GetRoot();
                    for (const uint32_t index : edit.elements[*field.element].path) {
                        element = index < element->children.size() ? element->children[index].Get() : nullptr;
                        if (element == nullptr) {
                            break;
                        }
                        key.elements.push_back(element->name);
                    }
                    if (element == nullptr) {
                        continue;
                    }
                    // To the node file a renamed element left its list and another came
                    if (field.part.empty() && StringView(field.field->name) == kNameField) {
                        keys.push_back(EditKey::OfElementList(node.GetRuntimeId(), type, ordinal));
                    }
                }
                keys.push_back(eastl::move(key));
            }
        }

        /// Whether @p a of @p edit and @p b of @p other, two differences of one component from the values it holds now, are of the same field
        bool IsSameField(const ComponentEdit& edit, const EditedField& a, const ComponentEdit& other, const EditedField& b) {
            if (a.field != b.field || a.part != b.part || a.element.has_value() != b.element.has_value()) {
                return false;
            }
            return !a.element || (edit.elements[*a.element].path == other.elements[*b.element].path && edit.elements[*a.element].nameAfter == other.elements[*b.element].nameAfter);
        }

        const EditedField* FindSameField(const ComponentEdit& edit, const EditedField& field, const ComponentEdit& other) {
            const auto found = eastl::find_if(other.fields.begin(), other.fields.end(), [&](const EditedField& candidate) { return IsSameField(edit, field, other, candidate); });
            return found != other.fields.end() ? found : nullptr;
        }

        void DropUnchanged(ComponentEdit& edit) {
            edit.fields.erase(eastl::remove_if(edit.fields.begin(), edit.fields.end(), [](const EditedField& field) { return field.before == field.after; }), edit.fields.end());
        }

        /// Writes `before` of @p edit into @p component
        void WriteBack(IComponent& component, ComponentEdit edit) {
            if (!edit.fields.empty()) {
                // False only for what is gone, which the difference does not name
                static_cast<void>(ComponentEditCommand(AddressOf(component), eastl::move(edit)).Apply(component, EditSide::Before));
            }
        }

    }  // namespace

    void SceneEditHistory::Bind(Scene& scene) {
        const uint64_t root = scene.GetRootNode().GetRuntimeId();
        if (root == _scene) {
            return;
        }
        DiscardGroup();
        const bool dirty = IsBoundDirty();
        if (_scene == 0) {
            _changedOutside = dirty;
        } else {
            if (dirty) {
                AddOnce(_left, _scene);
            }
            _changedOutside = false;
        }
        _changedOutside = Take(_left, root) || _changedOutside;
        _steps.Clear();
        _journal.Clear();
        _scene = root;
    }

    void SceneEditHistory::Record(String label, UniquePtr<IEditCommand> command, StringView mergeTarget, Vector<EditKey> keys) {
        EditStep step{eastl::move(label), String(mergeTarget.data(), mergeTarget.size()), {}};
        step.commands.push_back(eastl::move(command));
        JournalInto(step, eastl::move(keys));
        PushStep(eastl::move(step));
    }

    void SceneEditHistory::JournalInto(EditStep& step, Vector<EditKey> keys) {
        if (_journalPaused) {
            return;
        }
        Vector<EditKey> added;
        for (EditKey& key : keys) {
            if (_journal.Add(key)) {
                added.push_back(eastl::move(key));
            }
        }
        if (!added.empty()) {
            step.commands.push_back(MakeUnique<EditJournalCommand>(eastl::move(added), Vector<EditKey>{}));
        }
    }

    void SceneEditHistory::RenumberInto(EditStep& step, uint64_t node, StringView type, FunctionRef<Optional<uint32_t>(uint32_t)> renumber) {
        Vector<EditKey> taken;
        Vector<EditKey> added;
        _journal.Renumber(node, type, renumber, taken, added);
        if (!taken.empty() || !added.empty()) {
            step.commands.push_back(MakeUnique<EditJournalCommand>(eastl::move(added), Vector<EditKey>{}, eastl::move(taken)));
        }
    }

    void SceneEditHistory::ForgetEdit(const EditKey& key) {
        const Optional<EditKey> left = _journal.ForgetRecord(key);
        if (left && _group) {
            // Outside a group the step would hold no edit, which the history does not keep
            _group->commands.push_back(MakeUnique<EditJournalCommand>(Vector<EditKey>{}, Vector<EditKey>{*left}));
        }
    }

    void SceneEditHistory::PushStep(EditStep step) {
        if (!_group) {
            step.author = AskAuthor();
            TakeBackKeys(_steps.Push(eastl::move(step)));
            return;
        }
        if (_group->commands.empty() && !step.commands.empty()) {
            ++_versionOffset;  // the scene is dirty from its first command, which no step shows yet
        }
        // An edit with no control call behind it cannot be refused, so the person's may join an agent's group
        _group->mixed = _group->mixed || (IsAgentAuthor(_group->author) && !IsAgentAuthor(AskAuthor()));
        for (UniquePtr<IEditCommand>& command : step.commands) {
            _group->commands.push_back(eastl::move(command));
        }
    }

    void SceneEditHistory::TakeBackKeys(const Optional<EditStep>& step) {
        if (!step) {
            return;
        }
        // Last first, as an undo applies them: a new numbering holds only in its place among the others
        for (size_t i = step->commands.size(); i > 0; --i) {
            if (const auto* const keys = dynamic_cast<const EditJournalCommand*>(step->commands[i - 1].get())) {
                keys->Apply(_journal, EditSide::Before);
            }
        }
    }

    void SceneEditHistory::BeginGroup(Scene& scene, String label, uint64_t owner) {
        Bind(scene);
        if (_group) {
            _group->nestedMarks.push_back(_group->commands.size());
            return;
        }
        // Moved in: libstdc++ takes a nested class with member initializers for not default constructible, and emplace() without arguments does not compile
        OpenGroup& group = _group.emplace(OpenGroup{});
        group.label = eastl::move(label);
        group.author = AskAuthor();
        group.owner = owner;
    }

    bool SceneEditHistory::EndGroup() {
        if (!_group) {
            return false;
        }
        if (!_group->nestedMarks.empty()) {
            const size_t mark = _group->nestedMarks.back();
            _group->nestedMarks.pop_back();
            return _group->commands.size() > mark;
        }
        OpenGroup group = eastl::move(*_group);
        _group.reset();
        if (group.commands.empty()) {
            return false;
        }
        const uint64_t version = _steps.Version();
        EditStep step{eastl::move(group.label), {}, eastl::move(group.commands), eastl::move(group.author)};
        step.mixed = group.mixed;
        step.savedWhileOpen = group.savedWhileOpen;
        TakeBackKeys(_steps.Push(eastl::move(step)));
        ++_versionOffset;
        if (group.savedWhileOpen) {
            MarkChangedOutside();  // the file holds a state that no position of the steps reaches
        }
        return _steps.Version() != version;
    }

    bool SceneEditHistory::EndWholeGroup() {
        if (_group) {
            _group->nestedMarks.clear();
        }
        return EndGroup();
    }

    EditResult SceneEditHistory::RollbackGroup(Scene& scene) {
        if (!_group || !IsBoundTo(scene) || !_group->nestedMarks.empty()) {
            return EditResult::NothingToDo;
        }
        // Ahead of dropping the group, whose values an edit under it must leave alone
        if (eastl::any_of(_group->commands.begin(), _group->commands.end(), [](const UniquePtr<IEditCommand>& command) { return !command->HasNoChange(); })) {
            SceneEditApplyingEvent::Emit(&scene);
        }
        OpenGroup group = eastl::move(*_group);
        _group.reset();
        if (group.commands.empty()) {
            return EditResult::NothingToDo;
        }
        // Undone as a step of a history of its own, so the apply function, the drop-and-warn rule and the order are those of an undo
        CommandHistory held;
        TakeBackKeys(held.Push(EditStep{eastl::move(group.label), {}, eastl::move(group.commands), eastl::move(group.author)}));
        const EditResult result = ApplySteps(scene, [&](CommandHistory::ApplyCommand apply) { return held.Undo(apply); });
        ++_versionOffset;
        if (group.savedWhileOpen) {
            MarkChangedOutside();
        }
        return result;
    }

    void SceneEditHistory::DiscardGroup() {
        if (!_group) {
            return;
        }
        OpenGroup group = eastl::move(*_group);
        _group.reset();
        if (group.commands.empty()) {
            return;
        }
        LOG_WARNING("The open edit group '{}' held {} edits and was dropped: the scene it was for changed", group.label, group.commands.size());
        ++_versionOffset;
        MarkChangedOutside();
    }

    IntrusivePtr<SceneNode> SceneEditHistory::AddNode(Scene& scene, PoolString name, SceneNode* parent, size_t index) {
        Bind(scene);
        if (parent != nullptr && !IsInScene(scene, *parent)) {
            return {};
        }
        IntrusivePtr<SceneNode> node = scene.CreateNode(name, parent);
        node->SetGenerated(false);
        scene.MoveNode(*node, parent, index);
        RecordAddedNode(scene, *node);
        return node;
    }

    bool SceneEditHistory::RecordAddedNode(Scene& scene, SceneNode& node) {
        Bind(scene);
        if (!IsBelowRoot(scene, node)) {
            return false;
        }
        Record("Add {}"_format(node.GetName().CStr()), MakeUnique<SceneNodePresenceCommand>(node, true), {}, {EditKey::OfChildAdded(node.GetParent()->GetRuntimeId(), node.GetRuntimeId())});
        return true;
    }

    bool SceneEditHistory::RemoveNode(Scene& scene, SceneNode& node) {
        Bind(scene);
        if (!IsBelowRoot(scene, node)) {
            return false;
        }
        // Ahead of the snapshot the removal takes
        SceneEvents::SceneNodeRemovingEvent::Emit(&scene, &node);
        String label = "Delete {}"_format(node.GetName().CStr());
        // The node is gone after the removal: its parent and its name are asked first
        EditKey removed = _journal.NextChildRemoval(node.GetParent()->GetRuntimeId(), node.GetName());
        UniquePtr<SceneNodePresenceCommand> removal = MakeUnique<SceneNodePresenceCommand>(node, false);
        SceneEditEffect effect;
        if (!removal->Apply(scene, EditSide::After, effect)) {
            return false;
        }
        Record(eastl::move(label), eastl::move(removal), {}, {eastl::move(removed)});
        return true;
    }

    IntrusivePtr<SceneNode> SceneEditHistory::DuplicateNode(Scene& scene, SceneNode& node) {
        Bind(scene);
        IntrusivePtr<SceneNode> copy;
        {
            const AuthoredView authored(scene);  // what a draw wrote into the node is no data of it to copy
            copy = scene.DuplicateNode(node);
        }
        if (copy) {
            const uint64_t parent = copy->GetParent() != nullptr ? copy->GetParent()->GetRuntimeId() : 0;
            Record("Duplicate {}"_format(node.GetName().CStr()), MakeUnique<SceneNodePresenceCommand>(*copy, true), {}, {EditKey::OfChildAdded(parent, copy->GetRuntimeId())});
        }
        return copy;
    }

    bool SceneEditHistory::MoveNode(Scene& scene, SceneNode& node, SceneNode* newParent, size_t index) {
        Bind(scene);
        const NodePlace before = PlaceOf(node);
        return scene.MoveNode(node, newParent, index) && RecordMovedNode(scene, node, before);
    }

    bool SceneEditHistory::RecordMovedNode(Scene& scene, SceneNode& node, const NodePlace& before) {
        Bind(scene);
        if (!IsBelowRoot(scene, node) || PlaceOf(node) == before) {
            return false;
        }
        // Removed from the old parent by name, added to the new one by id
        const NodePlace after = PlaceOf(node);
        Record("Move {}"_format(node.GetName().CStr()), MakeUnique<SceneNodeMoveCommand>(node.GetRuntimeId(), before, after), {},
               {_journal.NextChildRemoval(before.parent, node.GetName()), EditKey::OfChildAdded(after.parent, node.GetRuntimeId())});
        return true;
    }

    bool SceneEditHistory::AddComponent(Scene& scene, SceneNode& node, IntrusivePtr<IComponent> component) {
        Bind(scene);
        if (!TakesComponent(scene, node) || !component || component->TryGetNode() != nullptr) {
            return false;
        }
        const StringView type = component->GetTypeMeta().typeName;
        EditStep step{"Add {} to {}"_format(type, node.GetName().CStr()), {}, {}};
        if (const IntrusivePtr<IComponent> replaced = component->AllowsSeveral() ? IntrusivePtr<IComponent>{} : node.GetComponent(type)) {
            SceneEvents::SceneComponentRemovingEvent::Emit(&scene, &node, replaced.Get());
            UniquePtr<SceneComponentPresenceCommand> removal = MakeUnique<SceneComponentPresenceCommand>(*replaced, false);
            SceneEditEffect effect;
            if (!removal->Apply(scene, EditSide::After, effect)) {
                return false;
            }
            step.commands.push_back(eastl::move(removal));
        }
        node.AddComponent(component);
        step.commands.push_back(MakeUnique<SceneComponentPresenceCommand>(*component, true));
        JournalInto(step, {EditKey::OfComponent(node.GetRuntimeId(), type, ComponentOrdinalOf(node, *component))});
        PushStep(eastl::move(step));
        return true;
    }

    bool SceneEditHistory::InsertComponent(Scene& scene, SceneNode& node, IntrusivePtr<IComponent> component, size_t index) {
        Bind(scene);
        const IComponent* const inserted = component.Get();
        if (!TakesComponent(scene, node) || !node.InsertComponent(eastl::move(component), index)) {
            return false;
        }
        const StringView type = inserted->GetTypeMeta().typeName;
        const uint32_t ordinal = ComponentOrdinalOf(node, *inserted);
        EditStep step{"Add {} to {}"_format(type, node.GetName().CStr()), {}, {}};
        step.commands.push_back(MakeUnique<SceneComponentPresenceCommand>(*inserted, true));
        // Only when it displaced one: keys past the last belong to what left from there, and stay as they are
        if (ordinal + 1 < CountOfClass(node, type)) {
            RenumberInto(step, node.GetRuntimeId(), type, [ordinal](uint32_t at) -> Optional<uint32_t> { return at < ordinal ? at : at + 1; });
        }
        JournalInto(step, {EditKey::OfComponent(node.GetRuntimeId(), type, ordinal)});
        PushStep(eastl::move(step));
        return true;
    }

    bool SceneEditHistory::RemoveComponent(Scene& scene, SceneNode& node, StringView typeName) {
        Bind(scene);
        const IntrusivePtr<IComponent> component = node.GetComponent(typeName);
        return component && RemoveComponent(scene, node, *component);
    }

    bool SceneEditHistory::RemoveComponent(Scene& scene, SceneNode& node, IComponent& component) {
        Bind(scene);
        if (!IsInScene(scene, node) || component.TryGetNode() != &node) {
            return false;
        }
        // Ahead of the snapshot the removal takes
        SceneEvents::SceneComponentRemovingEvent::Emit(&scene, &node, &component);
        // The component is gone after the removal: what the journal needs of it is asked first
        const StringView type = component.GetTypeMeta().typeName;
        const Optional<PoolString> identity = component.AllowsSeveral() ? Optional<PoolString>(SeveralIdentityOf(component)) : Optional<PoolString>();
        const uint32_t ordinal = ComponentOrdinalOf(node, component);
        UniquePtr<SceneComponentPresenceCommand> removal = MakeUnique<SceneComponentPresenceCommand>(component, false);
        SceneEditEffect effect;
        if (!removal->Apply(scene, EditSide::After, effect)) {
            return false;
        }
        EditStep step{"Remove {} from {}"_format(type, node.GetName().CStr()), {}, {}};
        step.commands.push_back(eastl::move(removal));
        // Those behind it move up, and the one that takes its place takes its keys' place too
        if (ordinal < CountOfClass(node, type)) {
            RenumberInto(step, node.GetRuntimeId(), type, [ordinal](uint32_t at) -> Optional<uint32_t> {
                if (at == ordinal) {
                    return {};
                }
                return at < ordinal ? at : at - 1;
            });
        }
        JournalInto(step, {identity ? RemovalKey(_journal, {}, node.GetRuntimeId(), type, *identity) : EditKey::OfComponent(node.GetRuntimeId(), type, ordinal)});
        PushStep(eastl::move(step));
        return true;
    }

    bool SceneEditHistory::MoveComponent(Scene& scene, SceneNode& node, IComponent& component, size_t index) {
        Bind(scene);
        if (!IsInScene(scene, node) || component.TryGetNode() != &node) {
            return false;
        }
        const size_t before = ComponentIndexOf(node, component);
        const uint32_t from = ComponentOrdinalOf(node, component);
        if (!node.MoveComponent(component, index) || ComponentIndexOf(node, component) == before) {
            return false;
        }
        const StringView type = component.GetTypeMeta().typeName;
        const uint32_t to = ComponentOrdinalOf(node, component);
        EditStep step{"Move {} of {}"_format(type, node.GetName().CStr()), {}, {}};
        step.commands.push_back(MakeUnique<SceneComponentMoveCommand>(component, before));
        if (from != to) {
            RenumberInto(step, node.GetRuntimeId(), type, [from, to](uint32_t at) -> Optional<uint32_t> {
                if (at == from) {
                    return to;
                }
                // Those between the two places close the gap
                if (from < to) {
                    return at > from && at <= to ? at - 1 : at;
                }
                return at >= to && at < from ? at + 1 : at;
            });
            // Which of those that changed places a comparison with the node file takes for moved is its own choice: each of them counts as removed and added
            Vector<EditKey> keys;
            uint32_t at = 0;
            for (const IntrusivePtr<IComponent>& other : node.GetComponents()) {
                if (other->GetTypeMeta().typeName != type) {
                    continue;
                }
                if (at >= eastl::min(from, to) && at <= eastl::max(from, to)) {
                    keys.push_back(RemovalKey(_journal, keys, node.GetRuntimeId(), type, SeveralIdentityOf(*other)));
                    keys.push_back(EditKey::OfComponent(node.GetRuntimeId(), type, at));
                }
                ++at;
            }
            JournalInto(step, eastl::move(keys));
        }
        PushStep(eastl::move(step));
        return true;
    }

    std::expected<ListEditResult, PropertyError> SceneEditHistory::InsertListElement(Scene& scene, IComponent& component, StringView path, Optional<size_t> at, StringView type) {
        return EditList(scene, component, path, true, at, type);
    }

    std::expected<ListEditResult, PropertyError> SceneEditHistory::InsertLoadedListElement(Scene& scene, IComponent& component, StringView path, Optional<size_t> at, IDeserializer& element) {
        return EditList(scene, component, path, true, at, {}, &element);
    }

    std::expected<ListEditResult, PropertyError> SceneEditHistory::RemoveListElement(Scene& scene, IComponent& component, StringView path, size_t at) {
        return EditList(scene, component, path, false, at, {});
    }

    std::expected<ListEditResult, PropertyError> SceneEditHistory::EditList(Scene& scene, IComponent& component, StringView path, bool insert, Optional<size_t> at, StringView type,
                                                                            IDeserializer* element) {
        Bind(scene);
        const SceneNode* const node = component.TryGetNode();
        if (node == nullptr || !IsInScene(scene, *node)) {
            return std::unexpected(PropertyError{PropertyErrorCode::not_found, "path '{}': the component is not in the scene"_format(path)});
        }
        const TypedRef object = TypedRef::Of(component);
        const StringView typeName = component.GetTypeMeta().typeName;
        String label = insert ? "Insert into {} of {}"_format(path, typeName) : "Remove from {} of {}"_format(path, typeName);
        const auto parsed = ParsePropertyPath(path);
        UICanvasComponent* const canvas = component.Cast<UICanvasComponent>();
        const auto apply = [&](ISerializer* removed) {
            if (!insert) {
                return BECore::RemoveListElement(object, path, *at, removed);
            }
            return element != nullptr ? BECore::InsertLoadedListElement(object, path, at, *element) : BECore::InsertListElement(object, path, at, type);
        };

        if (canvas != nullptr && parsed && IsCanvasTreeList(*parsed)) {
            if (insert && parsed->segments.back().text == "components") {
                const UIElement* const owner = FindCanvasListOwner(*canvas, *parsed);
                // The class of loaded data is what it names itself
                StringView added = type;
                if (element != nullptr) {
                    element->ReadAttributeView("type", added);
                }
                if (owner != nullptr && owner->HoldsComponent(added)) {
                    return std::unexpected(PropertyError{PropertyErrorCode::component_exists, "path '{}': the element holds a component of that class already"_format(path)});
                }
            }
            if (!insert) {
                // As SceneComponentPresenceCommand: the element's snapshot holds authored values
                CoreManager::GetDrawWriteLedger().Release(component);
            }
            BinarySerializer removed;
            const auto result = apply(&removed);
            if (result) {
                NotifyCanvasListChanged(*canvas, *parsed);
                Record(eastl::move(label), MakeUnique<CanvasListElementCommand>(component, *parsed, result->at, insert, insert ? Vector<uint8_t>{} : removed.GetData()), {},
                       {EditKey::OfElementList(node->GetRuntimeId(), typeName, ComponentOrdinalOf(*node, component))});
            }
            return result;
        }

        // Every other list is part of one field of the component or of an element of it, so a field change takes the edit back
        SceneEditCapture capture;
        IComponent* const edited[] = {&component};
        BeginEdit(scene, capture, edited);
        const auto result = apply(nullptr);
        if (result) {
            component.OnPropertyWritten(parsed->segments.front().text);
            if (!CommitEdit(scene, capture, label)) {
                MarkChangedOutside();  // a field the history cannot capture
            }
        }
        return result;
    }

    bool SceneEditHistory::RenameNode(Scene& scene, SceneNode& node, PoolString name, StringView mergeTarget) {
        Bind(scene);
        const PoolString before = node.GetName();
        if (!IsBelowRoot(scene, node) || name == before) {
            return false;
        }
        node.SetName(name);
        // Children pair by name, so to the node file a rename is one child removed and one added. One that is new here already has no name of the file's to lose
        Vector<EditKey> keys;
        const uint64_t parent = node.GetParent()->GetRuntimeId();
        if (const EditKey added = EditKey::OfChildAdded(parent, node.GetRuntimeId()); !_journal.Has(added)) {
            keys.push_back(_journal.NextChildRemoval(parent, before));
            keys.push_back(added);
        }
        Record("Rename to {}"_format(name.CStr()), MakeUnique<SceneNodeNameCommand>(node.GetRuntimeId(), before, name), mergeTarget, eastl::move(keys));
        return true;
    }

    bool SceneEditHistory::SetNodeLayer(Scene& scene, SceneNode& node, int32_t layer, StringView mergeTarget) {
        Bind(scene);
        const int32_t before = node.GetLayer();
        if (!IsBelowRoot(scene, node) || layer == before) {
            return false;
        }
        node.SetLayer(layer);
        Vector<EditKey> keys;
        keys.push_back({node.GetRuntimeId(), {}, 0, {}, {}, kLayerField});
        Record("Set the layer of {}"_format(node.GetName().CStr()), MakeUnique<SceneNodeLayerCommand>(node.GetRuntimeId(), before, layer), mergeTarget, eastl::move(keys));
        return true;
    }

    void SceneEditHistory::BeginEdit(Scene& scene, SceneEditCapture& capture, Span<IComponent* const> components) {
        Bind(scene);
        capture._targets.resize(components.size());
        for (size_t i = 0; i < components.size(); ++i) {
            SceneEditCapture::Target& target = capture._targets[i];
            target.component = IntrusivePtr<IComponent>(components[i]);
            target.state.Capture(*components[i]);
            CoreManager::GetDrawWriteLedger().NoteApplying(*components[i], target.drawn);
            target.begun.reset();
            target.begunDrawn.fields.clear();
            target.suspended.reset();
        }
        capture._ids.clear();
        capture._scene = _scene;
        capture._stepNumber = _steps.GetStepNumber();
        capture._groupSize = GroupSize();
    }

    Optional<PoolString> SceneEditHistory::MakeReference(Scene& scene, SceneEditCapture& capture, const SceneNode& from, SceneNode& target) {
        Bind(scene);
        if (capture._scene != _scene || !IsInScene(scene, from) || !IsInScene(scene, target) || target.HasEditorFlag(EditorFlags::Locked)) {
            return {};
        }
        if (target.IsGeneratedInTree()) {
            return {};
        }
        Vector<GivenNodeId> given;
        const Optional<PoolString> text = MakeReferenceText(from, target, &given);
        const auto isLocked = [](const GivenNodeId& id) { return id.node->HasEditorFlag(EditorFlags::Locked); };
        if (eastl::any_of(given.begin(), given.end(), isLocked)) {
            for (const GivenNodeId& id : given) {
                if (id.isInstanceId) {
                    id.node->SetInstanceId({});
                } else {
                    id.node->SetRefId({});
                }
            }
            return {};
        }
        for (const GivenNodeId& id : given) {
            capture._ids.push_back({id.node->GetRuntimeId(), id.isInstanceId ? id.node->GetInstanceId() : id.node->GetRefId(), id.isInstanceId});
        }
        return text;
    }

    bool SceneEditHistory::CommitEdit(Scene& scene, SceneEditCapture& capture, StringView label, StringView mergeTarget) {
        Bind(scene);
        if (eastl::exchange(capture._scene, uint64_t{0}) != _scene) {
            return false;
        }
        EditStep step{String(label.data(), label.size()), String(mergeTarget.data(), mergeTarget.size()), {}};
        Vector<EditKey> keys;
        // Ahead of the fields, so that a redo has the ids in place when a component hears of the text that names them
        for (const SceneEditCapture::GivenId& given : capture._ids) {
            keys.push_back({given.node, {}, 0, {}, {}, given.isInstanceId ? kNodeInstanceIdAttribute : kNodeRefIdAttribute});
            step.commands.push_back(MakeUnique<SceneNodeIdCommand>(given.node, given.id, given.isInstanceId));
        }
        capture._ids.clear();
        for (const SceneEditCapture::Target& target : capture._targets) {
            IComponent& component = *target.component;
            const SceneNode* const node = component.TryGetNode();
            if (node == nullptr || !IsInScene(scene, *node)) {
                continue;
            }
            GiveWayToOthers(capture, target);
            ComponentEdit edit = target.state.Diff(component);
            if (edit.elementTreeChanged) {
                MarkChangedOutside();
            }
            // A step holds no value a draw wrote: an undo would give it to a save as authored
            CoreManager::GetDrawWriteLedger().MakeAuthored(component, target.state, target.drawn, target.begunDrawn, edit);
            if (!edit.fields.empty()) {
                KeysOfEdit(keys, _journal, component, edit);
                step.commands.push_back(MakeUnique<ComponentEditCommand>(AddressOf(component), eastl::move(edit)));
            }
        }
        if (step.commands.empty()) {
            return false;
        }
        JournalInto(step, eastl::move(keys));
        PushStep(eastl::move(step));
        return true;
    }

    void SceneEditHistory::SuspendEdit(Scene& scene, SceneEditCapture& capture) {
        if (capture._scene != _scene) {
            return;
        }
        for (SceneEditCapture::Target& target : capture._targets) {
            IComponent& component = *target.component;
            const SceneNode* const node = component.TryGetNode();
            if (node == nullptr || !IsInScene(scene, *node)) {
                continue;
            }
            // Ahead of what is kept to be written again: a part that is not the editor's change is none to write
            GiveWayToOthers(capture, target);
            ComponentEdit edit = target.state.Diff(component);
            // What the edit authored: a draw may have written over what it wrote
            CoreManager::GetDrawWriteLedger().MakeAuthored(component, target.state, target.drawn, target.begunDrawn, edit);
            KeepRecorded(component, capture, target.drawn, edit);
            if (!edit.fields.empty()) {
                target.suspended = MakeUnique<ComponentEditCommand>(AddressOf(component), eastl::move(edit));
                // False only for what is gone, which the difference does not name
                static_cast<void>(target.suspended->Apply(component, EditSide::Before));
            }
            TakeBackDrawn(capture, target);
        }
    }

    void SceneEditHistory::GiveWayToOthers(const SceneEditCapture& capture, const SceneEditCapture::Target& target) const {
        // Without either, what the others left is what the editor began from
        if (!target.begun && _steps.GetStepNumber() == capture._stepNumber && GroupSize() <= capture._groupSize) {
            return;
        }
        IComponent& component = *target.component;
        UICanvasComponent* const canvas = component.Cast<UICanvasComponent>();
        const ComponentEditState& begun = target.begun ? *target.begun : target.state;
        const ComponentEdit written = begun.Diff(component);
        // From what the others left, in a rebased capture and in the steps recorded since it, to what is there now
        ComponentEdit edit = target.state.Diff(component);
        TakeRecorded(component, capture, target.drawn, edit);
        for (EditedField& field : edit.fields) {
            if (field.element) {
                const UIElementPath& path = edit.elements[*field.element].path;
                // What the editor began from is unknown for an element that a list edit brought to the path
                if (!begun.HoldsAt(*FindElementAt(canvas->GetRoot(), path), path, field.part)) {
                    field.before = field.after;
                    continue;
                }
            }
            // A field that `written` does not name holds what the editor began from, and none of it is the editor's
            if (const EditedField* const mine = FindSameField(edit, field, written)) {
                field.before = mine->before == field.before ? field.after : MergeFieldText(mine->before, field.after, field.before);
            }
        }
        DropUnchanged(edit);
        WriteBack(component, eastl::move(edit));
    }

    void SceneEditHistory::TakeBackDrawn(const SceneEditCapture& capture, const SceneEditCapture::Target& target) {
        CoreManager::GetDrawWriteLedger().TakeBack(*target.component, target.state, target.drawn, [&](ComponentEdit& edit) {
            // The steps of a scene that was left by a switch are dropped, and name nothing
            if (capture._scene == _scene) {
                TakeRecorded(*target.component, capture, target.drawn, edit);
            }
        });
    }

    void SceneEditHistory::RebaseEdit(Scene& scene, SceneEditCapture& capture) {
        Bind(scene);
        if (capture._scene != _scene) {
            return;
        }
        for (SceneEditCapture::Target& target : capture._targets) {
            IComponent& component = *target.component;
            const SceneNode* const node = component.TryGetNode();
            const bool attached = node != nullptr && IsInScene(scene, *node);
            UniquePtr<ComponentEditCommand> suspended = eastl::move(target.suspended);
            if (suspended && attached) {
                // A field may hold several settings: of one that the steps changed too, only what the edit had changed is written again
                const ComponentEdit stepped = target.state.Diff(component);
                ComponentEdit again = suspended->GetEdit();
                // The steps may have renamed an element or taken a rename back, and it is written under the name it has now: the one `stepped` found, else the
                // captured one. `again` names what SuspendEdit() met ahead of the steps, which may be neither
                for (EditedElement& element : again.elements) {
                    PoolString name = target.state.FindElementName(element.path);
                    for (const EditedElement& renamed : stepped.elements) {
                        if (renamed.path == element.path) {
                            name = renamed.nameAfter;
                            break;
                        }
                    }
                    element.nameBefore = name;
                    element.nameAfter = name;
                }
                for (EditedField& field : again.fields) {
                    if (const EditedField* const left = FindSameField(again, field, stepped)) {
                        field.after = MergeFieldText(field.before, field.after, left->after);
                    }
                }
                suspended = MakeUnique<ComponentEditCommand>(suspended->GetAddress(), eastl::move(again));
            }
            if (!target.begun) {
                target.begun = eastl::move(target.state);
                target.begunDrawn = eastl::exchange(target.drawn, {});
            }
            target.state.Capture(component);
            CoreManager::GetDrawWriteLedger().NoteApplying(component, target.drawn);
            if (suspended && attached) {
                // False for an element that the steps moved or renamed, which the edit can no longer name
                static_cast<void>(suspended->Apply(component, EditSide::After));
            }
        }
        capture._stepNumber = _steps.GetStepNumber();
        capture._groupSize = GroupSize();
    }

    void SceneEditHistory::CancelEdit(Scene& scene, SceneEditCapture& capture) {
        // A committed edit keeps its targets, and nothing of it is to be taken back
        if (!capture.IsOpen()) {
            capture.Release();
            return;
        }
        for (SceneEditCapture::Target& target : capture._targets) {
            IComponent& component = *target.component;
            const SceneNode* const node = component.TryGetNode();
            if (node == nullptr || !IsInScene(scene, *node)) {
                continue;
            }
            // Without a rebase the editor's own write-back is all there is to do to the values
            if (target.begun) {
                // From what the rebase took to what is there now, and from what the editor began from to the same
                ComponentEdit edit = target.state.Diff(component);
                const ComponentEdit sinceBegun = target.begun->Diff(component);
                for (EditedField& field : edit.fields) {
                    // What the editor put back gives way to the rebase whole; of a field written since then, only what still is as the editor began
                    if (const EditedField* const others = FindSameField(edit, field, sinceBegun); others != nullptr && others->before != field.after) {
                        field.before = MergeFieldText(others->before, field.after, field.before);
                    }
                }
                DropUnchanged(edit);
                // The steps of a scene that was left by a switch are dropped, and name nothing
                if (capture._scene == _scene) {
                    KeepRecorded(component, capture, target.drawn, edit);
                }
                WriteBack(component, eastl::move(edit));
            }
            TakeBackDrawn(capture, target);
        }
        capture.Release();
    }

    void SceneEditHistory::KeepRecorded(const IComponent& component, const SceneEditCapture& capture, const DrawnNotes& notes, ComponentEdit& edit) const {
        TakeRecorded(component, capture, notes, edit);
        DropUnchanged(edit);
        // ComponentEditCommand::Apply() looks an element up by the name it has ahead of the write: one whose name is not written keeps it
        for (size_t k = 0; k < edit.elements.size(); ++k) {
            const bool renamed = eastl::any_of(edit.fields.begin(), edit.fields.end(),
                                               [k](const EditedField& field) { return field.element == k && field.part.empty() && StringView(field.field->name) == kNameField; });
            if (!renamed) {
                edit.elements[k].nameBefore = edit.elements[k].nameAfter;
            }
        }
    }

    void SceneEditHistory::TakeRecorded(const IComponent& component, const SceneEditCapture& capture, const DrawnNotes& notes, ComponentEdit& edit) const {
        const ComponentAddress address = AddressOf(component);
        // The name of each element of the edit, followed from the one it was authored with at the capture through the renames of the steps
        Vector<PoolString> names;
        names.reserve(edit.elements.size());
        for (const EditedElement& element : edit.elements) {
            names.push_back(notes.AuthoredName(element.path, element.nameBefore));
        }
        const auto keep = [&](const Vector<UniquePtr<IEditCommand>>& commands, size_t from) {
            for (size_t c = from; c < commands.size(); ++c) {
                const auto* const recorded = dynamic_cast<const ComponentEditCommand*>(commands[c].get());
                if (recorded == nullptr || recorded->GetAddress() != address) {
                    continue;
                }
                const ComponentEdit& step = recorded->GetEdit();
                // The element of the edit that each element of the step is, by its path and the name it had then
                Vector<Optional<size_t>> matched(step.elements.size());
                for (size_t i = 0; i < step.elements.size(); ++i) {
                    for (size_t k = 0; k < edit.elements.size(); ++k) {
                        if (edit.elements[k].path == step.elements[i].path && names[k] == step.elements[i].nameBefore) {
                            matched[i] = k;
                            names[k] = step.elements[i].nameAfter;
                            break;
                        }
                    }
                }
                for (const EditedField& change : step.fields) {
                    for (EditedField& field : edit.fields) {
                        const bool sameObject = change.element ? field.element && matched[*change.element] == field.element : !field.element;
                        if (sameObject && field.field == change.field && field.part == change.part) {
                            field.before = change.after;
                        }
                    }
                }
            }
        };
        const size_t position = _steps.GetPosition();
        for (size_t i = _steps.FindPositionOf(capture._stepNumber).value_or(0); i < position; ++i) {
            keep(_steps.GetStep(i).commands, 0);
        }
        if (_group) {
            // The older ones are in the capture, and one may name a component that another has replaced since
            keep(_group->commands, capture._groupSize);
        }
    }

    EditResult SceneEditHistory::Undo(Scene& scene) {
        Bind(scene);
        return _steps.CanUndo() ? JumpTo(scene, _steps.GetPosition() - 1) : EditResult::NothingToDo;
    }

    EditResult SceneEditHistory::Redo(Scene& scene) {
        Bind(scene);
        return JumpTo(scene, _steps.GetPosition() + 1);
    }

    EditResult SceneEditHistory::JumpTo(Scene& scene, size_t position) {
        Bind(scene);
        // Told apart here, so that no SceneEditApplyingEvent is sent for steps that are not there
        if (_group || position == _steps.GetPosition() || position > _steps.GetStepCount()) {
            return EditResult::NothingToDo;
        }
        SceneEditApplyingEvent::Emit(&scene);
        return ApplySteps(scene, [&](CommandHistory::ApplyCommand apply) { return _steps.JumpTo(position, apply); });
    }

    EditResult SceneEditHistory::ApplySteps(Scene& scene, FunctionRef<EditResult(CommandHistory::ApplyCommand)> run) {
        SceneEditEffect effect;
        DrawWriteLedger& drawn = CoreManager::GetDrawWriteLedger();
        drawn.StepsApplying(scene);  // ahead of the steps, so that it can tell a drawn value they bring back from one that was there
        // A step puts its nodes back one at a time, and they may name each other
        Optional<Scene::ReferenceCheckHold> hold;
        hold.emplace(scene);
        const EditResult result = run([&](IEditCommand& command, EditSide side) {
            if (const auto* const keys = dynamic_cast<const EditJournalCommand*>(&command)) {
                keys->Apply(_journal, side);
                return true;
            }
            return ApplySceneEditCommand(scene, command, side, effect);
        });
        // Ahead of the event, whose handlers see a checked scene
        hold.reset();
        drawn.StepsApplied(scene);
        if (result != EditResult::NothingToDo) {
            SceneEditAppliedEvent::Emit(&scene, effect.node, effect.treeChanged);
        }
        return result;
    }

    void SceneEditHistory::MarkChangedOutside() {
        // Bound to none, which scene was meant is unknown: each loaded one takes the mark, so Forget() clears it and a later scene is not given it
        if (const SceneManager* const scenes = _scene == 0 ? CoreManager::FindSceneManager() : nullptr; scenes != nullptr && !scenes->GetScenes().empty()) {
            for (const IntrusivePtr<Scene>& scene : scenes->GetScenes()) {
                MarkChangedOutside(*scene);
            }
            return;
        }
        if (!_changedOutside) {
            _changedOutside = true;
            ++_versionOffset;
        }
    }

    void SceneEditHistory::MarkChangedOutside(Scene& scene) {
        const uint64_t root = scene.GetRootNode().GetRuntimeId();
        if (root == _scene) {
            MarkChangedOutside();
        } else if (AddOnce(_left, root)) {
            ++_versionOffset;
        }
    }

    bool SceneEditHistory::IsDirty(Scene& scene) const {
        const uint64_t root = scene.GetRootNode().GetRuntimeId();
        if (Holds(_setAside ? _setAside->left : _left, root)) {
            return true;
        }
        // A mark set while bound to no scene and none was loaded is for whichever is bound next
        const uint64_t bound = _setAside ? _setAside->scene : _scene;
        return (bound == 0 || bound == root) && (_setAside ? _setAside->boundDirty : IsBoundDirty());
    }

    void SceneEditHistory::MarkSaved() {
        MarkBoundSaved();
        if (!_left.empty()) {
            _left.clear();
            ++_versionOffset;
        }
        if (_setAside) {
            _setAside->savedInTrial = true;
        }
    }

    void SceneEditHistory::MarkSaved(Scene& scene) {
        const uint64_t root = scene.GetRootNode().GetRuntimeId();
        if (root == _scene || _scene == 0) {
            MarkBoundSaved();
        }
        if (Take(_left, root)) {
            ++_versionOffset;
        }
        if (!_setAside) {
            return;
        }
        if (_setAside->scene == 0 || _setAside->scene == root) {
            _setAside->savedInTrial = true;
        } else {
            AddOnce(_setAside->leftSavedInTrial, root);
        }
    }

    void SceneEditHistory::MarkBoundSaved() {
        if (_group && !_group->commands.empty()) {
            _group->savedWhileOpen = true;
        }
        if (_changedOutside) {
            _changedOutside = false;
            ++_versionOffset;
        }
        _steps.MarkSaved();
    }

    void SceneEditHistory::CollectHeldSources(Vector<PoolString>& into) const {
        const auto collect = [&into](const Vector<UniquePtr<IEditCommand>>& commands) {
            for (const UniquePtr<IEditCommand>& command : commands) {
                if (const auto* const held = dynamic_cast<const SceneEditCommand*>(command.get())) {
                    held->AppendHeldSources(into);
                }
            }
        };
        for (size_t i = 0; i < _steps.GetStepCount(); ++i) {
            collect(_steps.GetStep(i).commands);
        }
        if (_group) {
            collect(_group->commands);
        }
    }

    bool SceneEditHistory::AddressesGoneCanvas(Scene& scene) const {
        if (!IsBoundTo(scene)) {
            return false;
        }
        Vector<ComponentAddress> edited;  // canvases whose elements a command addresses
        Vector<ComponentAddress> taken;   // components that an applied command took away, and canvases an undo or a redo puts another screen on
        const auto collect = [&](const Vector<UniquePtr<IEditCommand>>& commands, bool applied) {
            for (const UniquePtr<IEditCommand>& command : commands) {
                if (const auto* const fields = dynamic_cast<const ComponentEditCommand*>(command.get())) {
                    if (!fields->GetEdit().elements.empty()) {
                        edited.push_back(fields->GetAddress());
                    }
                    const auto isSource = [](const EditedField& field) { return !field.element && field.field->name == "source"; };
                    if (fields->GetAddress().type == UICanvasComponent::GetStaticTypeName() && eastl::any_of(fields->GetEdit().fields.begin(), fields->GetEdit().fields.end(), isSource)) {
                        taken.push_back(fields->GetAddress());
                    }
                } else if (const auto* const list = dynamic_cast<const CanvasListElementCommand*>(command.get())) {
                    edited.push_back(list->GetAddress());
                } else if (const auto* const presence = dynamic_cast<const SceneComponentPresenceCommand*>(command.get()); presence && applied && !presence->IsPresentAfter()) {
                    taken.push_back(presence->GetAddress());
                }
            }
        };
        for (size_t i = 0; i < _steps.GetStepCount(); ++i) {
            collect(_steps.GetStep(i).commands, i < _steps.GetPosition());
        }
        if (_group) {
            collect(_group->commands, true);
        }
        return eastl::any_of(edited.begin(), edited.end(), [&](const ComponentAddress& canvas) {
            // By class and not by place: a component that left from ahead of the canvas moves it
            const SceneNode* const node = FindNodeByRuntimeId(scene.GetRootNode(), canvas.node);
            const auto isCanvas = [&canvas](const ComponentAddress& other) { return other.node == canvas.node && other.type == canvas.type; };
            return node == nullptr || !node->GetComponent(canvas.type) || eastl::any_of(taken.begin(), taken.end(), isCanvas);
        });
    }

    void SceneEditHistory::DropSteps() {
        DiscardGroup();
        const uint64_t version = Version();
        const bool dirty = IsBoundDirty();
        _steps.Clear();
        _changedOutside = dirty;
        ContinueVersion(version);
    }

    void SceneEditHistory::Forget(Scene& scene) {
        const uint64_t root = scene.GetRootNode().GetRuntimeId();
        if (root == _scene) {
            ClearBound();
        } else if (Take(_left, root)) {
            ++_versionOffset;
        }
    }

    void SceneEditHistory::Clear() {
        ClearBound();
        if (!_left.empty()) {
            _left.clear();
            ++_versionOffset;
        }
    }

    void SceneEditHistory::ClearBound() {
        if (_changedOutside) {
            _changedOutside = false;
            ++_versionOffset;
        }
        _steps.Clear();
        if (_group && !_group->commands.empty()) {
            ++_versionOffset;
        }
        _group.reset();
        _journal.Clear();
        _scene = 0;
    }

    void SceneEditHistory::OpenTrial() {
        if (_setAside) {
            return;
        }
        EndWholeGroup();  // the scenes are captured and restored around the trial: no group can span it
        const uint64_t version = Version();
        const bool dirty = IsDirty();
        const bool boundDirty = IsBoundDirty();
        _setAside.emplace(SetAside{eastl::exchange(_steps, CommandHistory{}),
                                   eastl::exchange(_scene, uint64_t{0}),
                                   eastl::exchange(_changedOutside, false),
                                   dirty,
                                   boundDirty,
                                   false,
                                   eastl::exchange(_journal, EditJournal{}),
                                   eastl::exchange(_left, {}),
                                   {}});
        ContinueVersion(version);
    }

    void SceneEditHistory::DropTrial() {
        if (!_setAside) {
            return;
        }
        EndWholeGroup();
        const uint64_t version = Version();
        _steps = eastl::move(_setAside->steps);
        _scene = _setAside->scene;
        _changedOutside = _setAside->changedOutside;
        _journal = eastl::move(_setAside->journal);
        _left = eastl::move(_setAside->left);
        for (const uint64_t saved : _setAside->leftSavedInTrial) {
            AddOnce(_left, saved);
        }
        if (_setAside->savedInTrial) {
            _steps.ForgetSavedPoint();
            _changedOutside = true;
        }
        _setAside.reset();
        ContinueVersion(version);
    }

    void SceneEditHistory::CollectUnsavedRects(Scene& scene, Vector<IntrusivePtr<UIElement>>& out) const {
        out.clear();
        if (scene.GetRootNode().GetRuntimeId() != _scene) {
            return;
        }
        const size_t position = _steps.GetPosition();
        if (const Optional<size_t> saved = _steps.GetSavedPosition()) {
            CollectRects(scene, _steps, eastl::min(position, *saved), eastl::max(position, *saved), position > *saved, true, out);
            return;
        }
        CollectRects(scene, _steps, 0, position, true, false, out);
        CollectRects(scene, _steps, position, _steps.GetStepCount(), false, false, out);
    }

    std::expected<void, PropertyError> CheckCanvasTreeInsert(const UICanvasComponent& canvas, const PropertyPath& path, Optional<size_t> at, StringView part) {
        const auto refuse = [&path](PropertyErrorCode code, StringView reason) {
            return std::unexpected(PropertyError{code, "path '{}': {}"_format(FormatPropertyPath(path.segments, path.segments.size()), reason)});
        };
        const UIElement* const owner = FindCanvasListOwner(canvas, path);
        if (owner == nullptr && path.segments.size() > 1) {
            return refuse(PropertyErrorCode::not_found, "no element is at that position");
        }
        const bool isPart = path.segments.back().text == "components";
        const size_t size = isPart ? owner->components.size() : (owner != nullptr ? owner->children : canvas._elements).size();
        if (at.value_or(size) > size) {
            return refuse(PropertyErrorCode::out_of_range, "the position is outside the list");
        }
        if (size >= ReaderLimits::kMaxArrayElements) {
            return refuse(PropertyErrorCode::out_of_range, "the list is full");
        }
        if (isPart && owner->HoldsComponent(part)) {
            return refuse(PropertyErrorCode::component_exists, "the element holds a component of that class already");
        }
        return {};
    }

}  // namespace BECore
