#pragma once

#include <BECore/Edit/ComponentEditCommand.h>
#include <BECore/Edit/ComponentEditState.h>
#include <BECore/Edit/ReflectedEditState.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Types/Types.h>
#include <BECore/UI/UIComponent.h>
#include <BECore/UI/UIElement.h>
#include <BECore/Utils/FunctionRef.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    class AuthoredView;
    class IComponent;
    class Scene;
    class SceneNode;

    /// A field that a record of the DrawWriteLedger applied to when an edit of its component began
    struct DrawnField {
        IntrusivePtr<UIElement> element;  ///< null for a field of the component itself
        UIElementPath path;               ///< of the element
        StringView part;                  ///< the class of the UI component that has the field; empty for the element and the component
        const FieldDesc* field = nullptr;
        String authored;
        String drawn;
        PoolString authoredName;  ///< of the element, where the field is its name
    };

    /// What DrawWriteLedger::NoteApplying() took of one component
    struct DrawnNotes {
        Vector<DrawnField> fields;
        uint64_t hash = 0;  ///< moves when `fields` would be taken otherwise; 0 for none

        /// The name the element at @p path was authored with when these were taken, where it showed @p captured
        [[nodiscard]] PoolString AuthoredName(const UIElementPath& path, PoolString captured) const;
    };

    /**
     * @brief What the draws of the edited scenes wrote into authored components, with the values they wrote over, so that a save leaves those writes out.
     * `CoreManager::GetDrawWriteLedger()`. Main thread only
     *
     * Draws, looks and views do nothing outside the edit state of the PlaySession. The contract: `CLAUDE.md` of this folder, "What a draw writes".
     */
    class DrawWriteLedger {
    public:
        /// Ahead of what a draw of @p scene may write: looks at the records and captures the authored components
        void BeginDraw(Scene& scene);

        /// After that draw: what it changed is recorded
        void EndDraw(Scene& scene);

        /// Looks at the records of @p scene outside a draw: of another value than the drawn one only what differs counts as written, a record with nothing
        /// drawn left is superseded, and one whose component or element is gone from its node is dropped
        void Observe(Scene& scene);

        /// Ahead of an undo, a redo or a jump of the scene edit history in @p scene: looks as Observe(). Until StepsApplied() another value supersedes a
        /// record whole, since a step holds authored values
        void StepsApplying(Scene& scene);

        /// One of those steps wrote @p field (of @p element and its UI component @p part as in FindAuthoredText()), so what it holds is authored, the drawn
        /// value or not. Nothing outside of StepsApplying() to StepsApplied()
        void StepWrote(IComponent& component, const UIElement* element, StringView part, const FieldDesc& field);

        /// After those steps: a superseded record whose drawn value they brought back applies again
        void StepsApplied(Scene& scene);

        /**
         * @brief The saved text that was authored for @p field, for a reader that must not write the scene as AuthoredView does
         *
         * @param element The element of the canvas @p component that has the field, or null for a field of the component
         * @param part The UI component of that element that has the field, or null
         * @return Null when no record applies to the field now. Good until the next call of the ledger
         */
        [[nodiscard]] const String* FindAuthoredText(IComponent& component, const UIElement* element, const UIComponent* part, const FieldDesc& field);

        /// The name @p element of the canvas @p component was authored with, for a reader as of FindAuthoredText()
        [[nodiscard]] PoolString FindAuthoredName(IComponent& component, const UIElement& element);

        /// Whether @p element of the canvas @p component goes by @p name, for whoever finds it by the name a step holds: it carries it, or was authored with it
        [[nodiscard]] bool IsNamed(IComponent& component, const UIElement& element, PoolString name);

        /// Takes into @p notes the records that apply to @p component, ahead of an edit of it. Allocates nothing while @p notes hold them already
        void NoteApplying(IComponent& component, DrawnNotes& notes);

        /**
         * @brief Makes both sides of @p edit authored values, and takes what is authored now in the fields it names
         *
         * A field whose two sides are then the same leaves @p edit. Every field of @p notes, and every one a draw first wrote since the capture, is looked
         * at, in the edit or not.
         *
         * @param captured The state of @p component that @p edit starts from, taken along with @p notes
         * @param begun The notes of the capture the editor began from, where @p captured is a newer one; else empty. A part that was drawn then and still
         * holds that drawn value is not the editor's change, and keeps what @p captured has authored
         * @param edit What differs in @p component since then, as ComponentEditState::Diff() answers it
         */
        void MakeAuthored(IComponent& component, const ComponentEditState& captured, const DrawnNotes& notes, const DrawnNotes& begun, ComponentEdit& edit);

        /**
         * @brief For an edit of @p component that has taken back what it wrote: in the fields a draw wrote, what is authored is again what it was at the
         * capture, whatever the draws made of their other parts since
         *
         * @param keepRecorded Gets those fields, `before` the authored value of the capture and `after` the live one, to put into `before` what somebody
         * else has authored since
         */
        void TakeBack(IComponent& component, const ComponentEditState& captured, const DrawnNotes& notes, FunctionRef<void(ComponentEdit&)> keepRecorded);

        /// Moves with the records that apply to the components of @p node and with their authored values; 0 when none applies. For a reader that keeps what it made of them
        [[nodiscard]] uint64_t HashApplying(SceneNode& node);

        /// Writes the authored values of the applying records of @p component back into it, through its hooks, and drops those records, ahead of an edit that
        /// makes its authored data another one
        void Release(IComponent& component);

        /// Drops the records of these nodes (SceneNode::GetRuntimeId()), whose objects were made anew from authored data
        void Forget(Span<const uint64_t> nodes);

        /// Lets go of the elements the records hold, ahead of a restore that makes every object anew: they are then found by path and name
        void ReleaseObjects();

        void Clear();

    private:
        friend class AuthoredView;

        /// One field a draw wrote
        struct Record {
            StringView componentType;       ///< the class name (`ClassMeta`, static storage)
            uint32_t componentOrdinal = 0;  ///< among the components of that type on the node
            IntrusivePtr<UIElement> element;
            UIElementPath path;       ///< empty for a field of the component itself
            PoolString elementName;   ///< of the element when it was last found
            PoolString authoredName;  ///< of the element on the authored side: another one where the field is its name
            StringView part;          ///< the class of the UI component that has the field; empty for the element and the component
            const FieldDesc* field = nullptr;
            String authored;
            String drawn;
            uint64_t seenHash = 0;    ///< of the field at the last look
            uint32_t view = 0;        ///< the AuthoredView that holds the authored value in the object; 0 for none
            bool atDrawn = false;     ///< the last look found the drawn value
            bool superseded = false;  ///< another value was seen outside a draw

            [[nodiscard]] bool Applies() const {
                return atDrawn && !superseded;
            }
        };

        /// Where the field of a record is now
        struct Target {
            TypedRef object;
            const FieldRef* field = nullptr;
        };

        /// One field of one component, as a record names it
        struct FieldPlace {
            StringView componentType;
            uint32_t componentOrdinal = 0;
            UIElement* element = nullptr;
            UIElementPath path;
            StringView part;
            const FieldDesc* field = nullptr;
        };

        /// What BeginDraw() captured of one component
        struct Slot {
            IntrusivePtr<IComponent> component;
            ComponentEditState state;
        };

        /// What an AuthoredView wrote into one component
        struct Written {
            IntrusivePtr<IComponent> component;
            UniquePtr<ComponentEditCommand> command;
        };

        /// The field @p field of @p element of the canvas @p component, or of its UI component of the class @p part; without an element, of the component
        [[nodiscard]] Optional<Target> TargetAt(IComponent& component, UIElement* element, StringView part, const FieldDesc& field);
        /// The record of that field among those of a node; `end()` when there is none
        [[nodiscard]] static Vector<Record>::iterator FindRecord(Vector<Record>& records, StringView componentType, uint32_t componentOrdinal, const UIElement* element, StringView part,
                                                                 const FieldDesc* field);
        /// Adds to @p edit, with the live value on both sides, every field it does not name that @p notes hold or a draw first wrote since the capture
        void AddUnchanged(IComponent& component, const ComponentEditState& captured, const DrawnNotes& notes, ComponentEdit& edit);
        /// Null when @p notes hold nothing of that field
        [[nodiscard]] static const DrawnField* FindNote(const DrawnNotes& notes, const UIElement* element, StringView part, const FieldDesc* field);
        /// Records that the field of @p place, which holds @p drawn, was authored as @p authored; the two the same end the record
        void SetRecord(SceneNode& node, Vector<Record>& records, const FieldPlace& place, String authored, PoolString authoredName, String drawn);
        /// For a record whose drawn value the object holds now
        static void MarkDrawn(const Target& target, Record& record);
        /// Finds the field of @p record below @p node, following its element; nothing when the component, the element or the UI component is gone
        [[nodiscard]] Optional<Target> Resolve(SceneNode& node, Record& record);
        void Look(const Target& target, Record& record);
        /// For a write of @p live over the drawn value of @p record: only what differs is the writer's, and what still is drawn stays so
        static void KeepDrawnParts(const Target& target, Record& record, String live);
        /// Looks at the records of @p node that no view holds and drops those whose target is gone. @p undone: the history has just applied steps
        void LookAtNode(SceneNode& node, bool undone);
        void LookAtScene(Scene& scene, bool undone);
        /// Records what @p edit, the difference a draw made to @p component, changed
        void RecordDrawn(IComponent& component, const ComponentEdit& edit);

        /// Adds to @p edit, of the component of @p record, the change from the authored to the drawn value
        static void AddToEdit(const Record& record, ComponentEdit& edit);

        /// Writes the authored side of every applying record of @p scene; the number of the view, 0 when it wrote nothing and needs no CloseView()
        [[nodiscard]] uint32_t OpenView(Scene& scene, Vector<Written>& written);
        void CloseView(uint32_t view, const Vector<Written>& written);

        /// By the runtime id of the node. Those of a node that is not in its scene stay: no other node ever gets its id, so only an undo or a Stop brings it back
        HashMap<uint64_t, Vector<Record>> _records;
        Vector<UniquePtr<Slot>> _slots;  // reused draw after draw, so that a settled one allocates nothing
        size_t _slotCount = 0;
        ReflectedFieldLayouts _layouts;
        const Scene* _drawn = nullptr;  // the scene between BeginDraw() and EndDraw()
        bool _applyingSteps = false;    // between StepsApplying() and StepsApplied()
        uint32_t _openViews = 0;
        uint32_t _lastView = 0;
    };

    /**
     * @brief While it lives, @p scene holds what was authored: every applying record of the DrawWriteLedger is written back, through the hooks of the
     * components (ComponentEditCommand::Apply); the drawn values return when it ends
     *
     * For whoever saves or copies the live objects. It nests, records nothing and does nothing outside the edit state. Nothing may draw the scene, and no
     * element of a canvas may be added, removed or moved, while it lives.
     */
    class AuthoredView {
    public:
        explicit AuthoredView(Scene& scene);
        ~AuthoredView();
        AuthoredView(const AuthoredView&) = delete;
        AuthoredView& operator=(const AuthoredView&) = delete;

    private:
        Vector<DrawWriteLedger::Written> _written;
        uint32_t _view = 0;
    };

}  // namespace BECore
