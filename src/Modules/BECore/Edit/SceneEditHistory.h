#pragma once

#include <BECore/Edit/CommandHistory.h>
#include <BECore/Edit/EditJournal.h>
#include <BECore/Edit/SceneEditCapture.h>
#include <BECore/Edit/SceneSnapshot.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Reflection/PropertyAccess.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/FunctionRef.h>
#include <BECore/Utils/MoveOnlyFunction.h>
#include <EASTL/algorithm.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    class IDeserializer;
    class UICanvasComponent;
    class UIElement;

    /**
     * @brief Does or records the edits of a scene, takes them back and knows whether the scene is saved. `CoreManager::GetSceneEditHistory()`.
     *
     * It is bound to one scene, named by the runtime id of its root node. A call that is given another scene binds it first (Bind). The unsaved mark is kept
     * for every scene that was left with one. It holds data only, no object of a scene. The editor lock (EditorFlags::Locked) is not asked here: whoever starts an edit asks it. The contract:
     * `CLAUDE.md` of this folder.
     *
     * The edits answer false (an empty pointer), with nothing recorded, for a node that is not in the tree of the scene, for the root where the root cannot
     * take them, and when nothing would change.
     */
    class SceneEditHistory {
    public:
        /**
         * @brief The group that BeginGroup() opened and EndGroup() has not ended: its commands are held here until the group ends
         *
         * The nesting marks and the saved flag are the history's own bookkeeping.
         */
        struct OpenGroup {
            String label;
            String author;       ///< asked of the author source when the group opened
            uint64_t owner = 0;  ///< whoever opened it, as the caller names them; 0 for none
            Vector<UniquePtr<IEditCommand>> commands;
            Vector<size_t> nestedMarks;   ///< the command count at each inner BeginGroup
            bool savedWhileOpen = false;  ///< MarkSaved() ran while the group held a command
            bool mixed = false;           ///< EditStep::mixed of the step it becomes

            /// The edits, not the journal commands that go with them
            [[nodiscard]] size_t GetEditCount() const {
                return eastl::count_if(commands.begin(), commands.end(), [](const UniquePtr<IEditCommand>& command) { return dynamic_cast<const EditJournalCommand*>(command.get()) == nullptr; });
            }
        };

        /**
         * @brief Binds to @p scene: the steps of another one are dropped, and its unsaved changes are remembered as its own, a change outside the history
         * from the next time it is bound
         *
         * A mark set while bound to no scene goes to the first one bound.
         */
        void Bind(Scene& scene);

        /// Whether the history is bound to @p scene, so that a call about it would not drop the steps of another one (Bind)
        [[nodiscard]] bool IsBoundTo(Scene& scene) const {
            return scene.GetRootNode().GetRuntimeId() == _scene;
        }

        /**
         * @brief Sets who an edit is made by: @p source is asked once for every step that is recorded, and its answer is the step's author
         *
         * A group's step has the author asked when the group opened; inside an agent's group it is asked for every edit too, to tell a person's one
         * (EditStep::mixed). The source stays through Clear(), OpenTrial() and DropTrial(); an empty
         * function (the default) leaves every author empty. The callable must outlive the history's use.
         */
        void SetAuthorSource(MoveOnlyFunction<String()> source) {
            _authorSource = eastl::move(source);
        }

        /// A new authored node under @p parent (the root when null), at @p index among its children as Scene::MoveNode counts it
        IntrusivePtr<SceneNode> AddNode(Scene& scene, PoolString name, SceneNode* parent = nullptr, size_t index = Scene::kAppend);
        bool RemoveNode(Scene& scene, SceneNode& node);
        /// Scene::DuplicateNode of what was authored: what only a draw wrote into the node is not copied (DrawWriteLedger)
        IntrusivePtr<SceneNode> DuplicateNode(Scene& scene, SceneNode& node);
        /// Scene::MoveNode, with its arguments
        bool MoveNode(Scene& scene, SceneNode& node, SceneNode* newParent, size_t index = Scene::kAppend);

        /// SceneNode::AddComponent: a component of the same type is replaced, and comes back with the undo, unless the type allows several. While the scenes
        /// are edited the scene root takes none, as no file would hold it
        bool AddComponent(Scene& scene, SceneNode& node, IntrusivePtr<IComponent> component);
        /// SceneNode::InsertComponent: a component that is initialized already, at @p index among those of @p node; it replaces none, so a second of a type that
        /// allows one is refused, and so is the scene root where AddComponent refuses it
        bool InsertComponent(Scene& scene, SceneNode& node, IntrusivePtr<IComponent> component, size_t index);
        /// Of the first component of the type
        bool RemoveComponent(Scene& scene, SceneNode& node, StringView typeName);
        bool RemoveComponent(Scene& scene, SceneNode& node, IComponent& component);
        /// SceneNode::MoveComponent, with its arguments
        bool MoveComponent(Scene& scene, SceneNode& node, IComponent& component, size_t index);

        /**
         * @brief BECore::InsertListElement on a component attached in @p scene, as a step: the element goes in, and the component hears OnPropertyWritten()
         *
         * The refusals are those of that function, with nothing recorded; a component that is not in the scene is `not_found`. A UI element of a canvas
         * holds one component of each class: a second one is `component_exists`.
         */
        std::expected<ListEditResult, PropertyError> InsertListElement(Scene& scene, IComponent& component, StringView path, Optional<size_t> at = {}, StringView type = {});
        /**
         * @brief InsertListElement() with BECore::InsertLoadedListElement: the element is a new object made of what the current scope of @p element holds
         *
         * What the load reports stays in @p element and the element goes in all the same, so a caller that must not take bad data checks it first.
         */
        std::expected<ListEditResult, PropertyError> InsertLoadedListElement(Scene& scene, IComponent& component, StringView path, Optional<size_t> at, IDeserializer& element);
        /// The same for BECore::RemoveListElement; the undo brings the element back
        std::expected<ListEditResult, PropertyError> RemoveListElement(Scene& scene, IComponent& component, StringView path, size_t at);

        /// With a @p mergeTarget, the renames of one gesture are one step (CommandHistory)
        bool RenameNode(Scene& scene, SceneNode& node, PoolString name, StringView mergeTarget = {});
        bool SetNodeLayer(Scene& scene, SceneNode& node, int32_t layer, StringView mergeTarget = {});

        /// Records a node that other code has just added
        bool RecordAddedNode(Scene& scene, SceneNode& node);
        /// Records a move that other code has made: @p before is PlaceOf() of the node ahead of it
        bool RecordMovedNode(Scene& scene, SceneNode& node, const NodePlace& before);

        /// Takes the state of @p components, which are attached in @p scene, ahead of whatever may write them
        void BeginEdit(Scene& scene, SceneEditCapture& capture, Span<IComponent* const> components);

        /**
         * @brief The text by which a reference of a component held by @p from names @p target (MakeReferenceText), for the caller to write into the field
         * while the edit of @p capture is open: the ids the nodes lack are given now and are part of the step CommitEdit() records
         *
         * Empty, with no id changed, when no edit of @p scene is open on @p capture, when no text reaches @p target, when @p target or a node that would
         * take an id is locked, and when @p target is generated or below a generated node: a file holds no such node, so the reference would dangle.
         */
        [[nodiscard]] Optional<PoolString> MakeReference(Scene& scene, SceneEditCapture& capture, const SceneNode& from, SceneNode& target);

        /**
         * @brief Records, as one step, what changed in the components of @p capture since BeginEdit, and closes it
         *
         * A component that left its node meanwhile is passed over. An element or a UI component of a canvas that was added, removed or moved meanwhile is
         * no field change: it counts as a change outside the history (InsertListElement and RemoveListElement make such a change a step). False when no step was recorded: nothing changed, or the edit
         * was open on another scene or not at all. The fields go into the edit journal (their new keys with the step), unless a JournalPause is alive.
         */
        bool CommitEdit(Scene& scene, SceneEditCapture& capture, StringView label, StringView mergeTarget = {});

        /**
         * @brief For an edit open while steps are about to be undone, redone or rolled back under it (SceneEditApplyingEvent), or while a control client's call
         * is about to run (ControlActingRunBeganEvent): what the edit has written so far gives way to what was authored when it began, so that none of it
         * passes for a value of the steps or of the call
         *
         * A field that a step recorded since then, or the open group, names keeps the value of that step. Nothing when no edit of @p scene is open on
         * @p capture.
         */
        void SuspendEdit(Scene& scene, SceneEditCapture& capture);

        /**
         * @brief The other half, after the steps or the call: takes the components as they are now, so that CommitEdit() records what changes from here on,
         * and then writes again what SuspendEdit() took back, over what was left
         *
         * Without a SuspendEdit() ahead of them it would take over what the edit has written too.
         */
        void RebaseEdit(Scene& scene, SceneEditCapture& capture);

        /**
         * @brief Closes an edit whose editor has put back the values it began from
         *
         * After a RebaseEdit() those are older than the steps applied under the edit, so what holds them again gets what the rebase took instead. What
         * was written since by others stays.
         */
        void CancelEdit(Scene& scene, SceneEditCapture& capture);

        /// While one is alive nothing the history records goes into the edit journal: a revert writes the prefab's values, which no person edited
        class JournalPause {
        public:
            explicit JournalPause(SceneEditHistory& history) : _history(history), _was(eastl::exchange(history._journalPaused, true)) {}
            ~JournalPause() {
                _history._journalPaused = _was;
            }
            JournalPause(const JournalPause&) = delete;
            JournalPause& operator=(const JournalPause&) = delete;

        private:
            SceneEditHistory& _history;
            bool _was;
        };

        /// Takes @p key out of the edit journal, as a revert says a field is the prefab's again. In a group its redo takes the key out again and its undo does not bring it back: that value may be
        /// code's
        void ForgetEdit(const EditKey& key);

        /**
         * @brief Makes one step, labelled @p label, of every edit of @p scene from here to EndGroup(): one undo takes all of them back
         *
         * The merge targets of those edits are not used. One group at a time and for one scene; Undo, Redo and JumpTo do nothing while it is open. @p owner is
         * kept for whoever asks GetOpenGroup(). A call while a group of this scene is open is nested: it joins that group, whose label, author and owner stay,
         * and only the outermost EndGroup() ends it. A group of another scene is dropped (Bind).
         */
        void BeginGroup(Scene& scene, String label, uint64_t owner = 0);

        /// Ends the group (the inner one of a nested pair only reports); false when no edit was recorded in it, which leaves no step and keeps the redo tail
        bool EndGroup();

        /**
         * @brief Takes back the commands of the open group, in reverse, and drops it: no step is recorded and the steps, the redo tail and the saved point stay
         *
         * `NothingToDo` for a group with no command (the group is closed all the same), for none open, for one that is not bound to @p scene (it stays) and
         * inside a nested BeginGroup. `StepDropped` when a command no longer fits; the rest is taken back. One SceneEditAppliedEvent.
         */
        EditResult RollbackGroup(Scene& scene);

        /**
         * @brief Drops the open group with its commands, which may name what is gone: one warning, and the scene counts as changed outside when it held a command
         *
         * For a group that cannot be rolled back (its scene is no longer the bound one); Bind() and DropSteps() do it themselves.
         */
        void DiscardGroup();

        /// The open group, null when none; the pointer is good until the group ends
        [[nodiscard]] const OpenGroup* GetOpenGroup() const {
            return _group ? &*_group : nullptr;
        }

        /// The open top step takes nothing more: call it where a gesture ends
        void SealStep() {
            _steps.Seal();
        }

        EditResult Undo(Scene& scene);
        EditResult Redo(Scene& scene);
        /// Undoes or redoes up to @p position of GetSteps()
        EditResult JumpTo(Scene& scene, size_t position);

        /// Whether any scene differs from its saved one, the bound one or one that was left. In a trial, what it was when the trial opened
        [[nodiscard]] bool IsDirty() const {
            return _setAside ? _setAside->dirty : IsBoundDirty() || !_left.empty();
        }

        /**
         * @brief Whether @p scene alone differs from the saved one: changed outside the history, not at the saved point, or an open group holds a command.
         * In a trial, what it was when the trial opened
         */
        [[nodiscard]] bool IsDirty(Scene& scene) const;

        /// The bound scene holds a change that no step takes back, until the next save. Bound to none, every loaded scene holds it
        void MarkChangedOutside();

        /// The same for @p scene, bound or not: the steps of the bound one stay
        void MarkChangedOutside(Scene& scene);

        /// Every scene is saved
        void MarkSaved();

        /// @p scene alone is saved, bound or not
        void MarkSaved(Scene& scene);

        /// Drops what is held of @p scene, which is being deleted: its mark, and the steps and the binding when it is the bound one
        void Forget(Scene& scene);

        /// Drops the steps and nothing else, for objects of the scene made anew by what is no step: what was unsaved stays so, what was saved stays so
        void DropSteps();

        /// Drops the steps, the binding and the unsaved marks of every scene; in a trial, those of the trial
        void Clear();

        /**
         * @brief Sets the steps, the binding and the unsaved marks aside and goes on with an empty history, for edits of a scene that will be thrown away (a Play)
         *
         * DropTrial() ends it. Nothing while a trial is open.
         */
        void OpenTrial();

        /**
         * @brief Throws away what the trial holds and brings back what OpenTrial() set aside: the caller has put the scene back to its state of that time
         *
         * A scene saved in the trial has another state in its file, so it comes back as changed outside. Nothing without a trial.
         */
        void DropTrial();

        /// Which fields were edited through this history, for the scene it is bound to: `CLAUDE.md` of this folder, "The edit journal"
        [[nodiscard]] EditJournal& GetJournal() {
            return _journal;
        }
        [[nodiscard]] const EditJournal& GetJournal() const {
            return _journal;
        }

        /// A trial is open: the steps held now are thrown away at its end
        [[nodiscard]] bool IsTrialOpen() const {
            return _setAside.has_value();
        }

        /**
         * @brief Whether a step, undone or not, or the open group addresses elements of a canvas that @p scene no longer holds: its node or component is
         * gone, a step took it away and another stands in its place, or a step writes its `source`. False for a scene the history is not bound to
         */
        [[nodiscard]] bool AddressesGoneCanvas(Scene& scene) const;

        /// Appends to @p into the node files that the steps, the redo tail and the open group hold data of, to bring back what is not in the scene
        /// (SceneEditCommand::AppendHeldSources)
        void CollectHeldSources(Vector<PoolString>& into) const;

        /// CommandHistory::MarkKept of GetSteps()
        void MarkKept(size_t first, size_t count) {
            _steps.MarkKept(first, count);
        }

        /// The steps, the position and the saved point, to show them
        [[nodiscard]] const CommandHistory& GetSteps() const {
            return _steps;
        }

        /// Moves with every change of the steps and of the unsaved mark, and with a trial that opens or ends
        [[nodiscard]] uint64_t Version() const {
            return _steps.Version() + _versionOffset;
        }

        /**
         * @brief The canvas elements of @p scene whose `style.rect` the steps say the saved scene may hold differently
         *
         * Those whose rect differs between the saved point and the current position; with no saved point to compare with, every one a step changed the rect
         * of. Each once. @p out is replaced. Nothing for a scene the history is not bound to.
         */
        void CollectUnsavedRects(Scene& scene, Vector<IntrusivePtr<UIElement>>& out) const;

    private:
        /// What a trial holds back until it ends
        struct SetAside {
            CommandHistory steps;
            uint64_t scene = 0;
            bool changedOutside = false;
            bool dirty = false;       ///< IsDirty() when the trial opened
            bool boundDirty = false;  ///< IsBoundDirty() then
            bool savedInTrial = false;
            EditJournal journal;
            Vector<uint64_t> left;
            Vector<uint64_t> leftSavedInTrial;  ///< other scenes a save of the trial wrote
        };

        /// The unsaved state of the bound scene, or the mark that waits for one
        [[nodiscard]] bool IsBoundDirty() const {
            return _changedOutside || !_steps.IsAtSavedPoint() || (_group && !_group->commands.empty());
        }

        /// The part of MarkSaved() that is about the bound scene
        void MarkBoundSaved();
        /// The part of Clear() that is about the bound scene
        void ClearBound();

        /// Inserts at @p at (the end when empty) a new element of @p type, or the one @p element holds when given; or removes there, which needs @p at
        std::expected<ListEditResult, PropertyError> EditList(Scene& scene, IComponent& component, StringView path, bool insert, Optional<size_t> at, StringView type,
                                                              IDeserializer* element = nullptr);
        /// A step of one command; @p keys go into the edit journal with it
        void Record(String label, UniquePtr<IEditCommand> command, StringView mergeTarget = {}, Vector<EditKey> keys = {});
        /// Puts @p keys into the edit journal, and those that were new into @p step as a command, so that undo and redo follow
        void JournalInto(EditStep& step, Vector<EditKey> keys);
        /// EditJournal::Renumber() of the components of @p type on @p node as part of @p step. A paused journal too: its keys have to name what is there
        void RenumberInto(EditStep& step, uint64_t node, StringView type, FunctionRef<Optional<uint32_t>(uint32_t)> renumber);
        /// Every step goes through here: into the open group, or onto the history
        void PushStep(EditStep step);
        /// Takes out of the edit journal what @p step put there, for a step CommandHistory::Push() did not keep; nothing for an empty one
        void TakeBackKeys(const Optional<EditStep>& step);
        /// Ends the group whatever its nesting, as EndGroup() ends the outermost one
        bool EndWholeGroup();
        /// In @p edit, the fields of @p component that are about to be written back to their `before`: one that a step recorded since @p capture was taken
        /// names is to get the value of that step, and leaves @p edit when it holds that. @p notes are those of the capture, for the names the steps know
        /// the elements by
        void KeepRecorded(const IComponent& component, const SceneEditCapture& capture, const DrawnNotes& notes, ComponentEdit& edit) const;
        /// The part of KeepRecorded() that puts the values of the steps into `before`, dropping no field
        void TakeRecorded(const IComponent& component, const SceneEditCapture& capture, const DrawnNotes& notes, ComponentEdit& edit) const;
        /// For an editor that writes a field whole from what it read at the press: a part of @p target that is still as the editor began, and that a rebase
        /// or a step recorded since changed, takes that value in the object
        void GiveWayToOthers(const SceneEditCapture& capture, const SceneEditCapture::Target& target) const;
        /// The number of commands the open group holds
        [[nodiscard]] size_t GroupSize() const {
            return _group ? _group->commands.size() : 0;
        }
        /// Ledger side of taking back what an edit wrote (DrawWriteLedger::TakeBack)
        void TakeBackDrawn(const SceneEditCapture& capture, const SceneEditCapture::Target& target);
        /// Runs @p run over the steps with the apply function of a scene edit, and announces what it did; the common part of JumpTo and RollbackGroup
        EditResult ApplySteps(Scene& scene, FunctionRef<EditResult(CommandHistory::ApplyCommand)> run);
        /// Makes Version() answer more than @p previous, whichever steps are held now
        void ContinueVersion(uint64_t previous) {
            _versionOffset = previous + 1 - _steps.Version();
        }

        String AskAuthor() const {
            return _authorSource ? _authorSource() : String{};
        }

        CommandHistory _steps;
        EditJournal _journal;
        MoveOnlyFunction<String()> _authorSource;
        Optional<SetAside> _setAside;  // holds a value while a trial is open
        Optional<OpenGroup> _group;    // holds a value while a group is open
        uint64_t _scene = 0;           // the runtime id of the root of the bound scene; 0 while bound to none
        Vector<uint64_t> _left;        // the roots of the scenes, other than the bound one, that hold unsaved changes; each once
        uint64_t _versionOffset = 0;   // what Version() adds to the version of the steps
        bool _changedOutside = false;
        bool _journalPaused = false;  // a JournalPause is alive
    };

    /**
     * @brief What SceneEditHistory::InsertLoadedListElement() refuses an insert into the tree list @p path of @p canvas for, told ahead of the load of the
     * element: a caller whose load interns names asks it first
     *
     * @param path A path IsCanvasTreeList() holds for
     * @param part The class of a UI component that goes into `components`, empty for an element
     */
    [[nodiscard]] std::expected<void, PropertyError> CheckCanvasTreeInsert(const UICanvasComponent& canvas, const PropertyPath& path, Optional<size_t> at, StringView part);

}  // namespace BECore
