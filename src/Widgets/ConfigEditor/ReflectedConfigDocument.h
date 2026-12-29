#pragma once

#include <BECore/Cook/ContentCooker.h>
#include <BECore/Cook/ContentRoot.h>
#include <BECore/Cook/EditableConfigs.h>
#include <BECore/Edit/CommandHistory.h>
#include <BECore/Edit/ReflectedEditState.h>
#include <BECore/Reflection/IDeserializer.h>
#include <BECore/Reflection/TypeInfo.h>
#include <BECore/Reflection/TypeRegistry.h>
#include <BECore/Reflection/TypedRef.h>
#include <BECore/Reflection/XmlSerializer.h>
#include <BECore/Types/Types.h>
#include <Widgets/ConfigEditor/ConfigEditCommands.h>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <pugixml.hpp>

namespace BECore {

    /**
     * @brief A config opened as live reflected objects over its XML document, and the writer of their changes back into it
     *
     * A config opens so when its stem has a cooker that makes its root object (`CookableConfig`) or an `EditableConfig` names it. It is read as the cook reads it
     * (strict values, a `ValueLinkScope` of the stem), and the elements of the root's factory lists are objects of their own,
     * disabled ones included. A list takes elements and gives them up (`InsertElement`, `RemoveElement`): the DOM changes at `Apply` alone, so the file
     * keeps every other element, comment and attribute as written.
     *
     * **Loading runs no hooks.** The objects are made and deserialized, never initialized: `Initialize` would start what the program
     * already runs (a sink subscribes to the log, a `FileSink` truncates its file). So a config that holds a pointer anywhere but in
     * those lists does not open (the reflected load of a pointer initializes what it makes), nor does an element of a type whose
     * destructor changes the program.
     *
     * An object is edited in place, through its `acceptVisitor`; `NoteChange` follows an edit. The document holds handles into the
     * DOM it was opened over: drop it before that DOM is replaced. With a history (`SetHistory`) the edits can be taken back.
     */
    class ReflectedConfigDocument {
    public:
        /// An object read from an element of the DOM
        struct Object {
            pugi::xml_node node;
            const TypeInfo* type = nullptr;
            OwnedObject object;
            /// What the object wrote right after its load: @ref node loads as this
            UniquePtr<XmlSerializer> base;
            /// Its fields as of the last change noted, which a step starts from; kept only with a history
            ReflectedEditState captured;
        };

        /// An element of a factory list
        struct Element : Object {
            const TypeInfo* writtenType = nullptr;  ///< What `type` of the node names
            bool enabled = true;                    ///< `enabled` of the node as it will be saved; not used with @ref hasEnabledField
            bool writtenEnabled = true;             ///< `enabled` of the node as it is
            bool hasEnabledField = false;           ///< The type reflects `enabled`: that field is the one control, and it writes the attribute
            /// Which element this is, kept through a removal and its undo: a position names another one after an insertion
            uint32_t id = 0;
        };

        /// The node of an element that was taken out of the document and is still in the DOM until the next `Apply`
        struct Detached {
            pugi::xml_node node;
            uint32_t id = 0;  ///< Of the element that was taken out
        };

        /// A factory list of the root
        struct List {
            StringView name;         ///< The field of the root, also the element of the document that holds the list
            StringView elementName;  ///< The elements of it the loader reads
            const TypeInfo* base = nullptr;
            Vector<const TypeInfo*> types;  ///< What an element can be, sorted by name
            Vector<Element> elements;       ///< In the order of the document; an element with no node is new, and `Apply` makes its node
            pugi::xml_node host;            ///< The element of the DOM that holds the list's own element: `Apply` makes it when the file has none
            Vector<Detached> detached;      ///< Taken out since the last `Apply`, which removes their nodes
        };

        /**
         * @brief Opens the config of stem @p stem whose root element is @p root
         *
         * A name that @p registry has no cooker for may be a document of a content root (`<root>/<type folder>/<id>`, `ContentRootRegistry::FindDocument`):
         * then @p root is its `<asset>` element and the object is the element of the folder's type inside the part the root names, which
         * the edits write back into; the other parts and the comments of the document stay as written.
         *
         * After those, a config that @p editable names (`EditableConfig`, by @p stem, else by the name of @p root) opens as its type, though no
         * cooker reads it: the file stays XML for its hand-written reader, and a list the registry names is written back with the file's own element name.
         *
         * The error is why the config cannot be edited as objects: no reflected type for the stem, a type this document cannot hold,
         * a content document without its object, or the first error of the read (an unknown or missing `type`, a malformed value).
         * Unknown keys are no error.
         */
        [[nodiscard]] static std::expected<ReflectedConfigDocument, String> Open(StringView stem, pugi::xml_node root, const ContentCookRegistry& registry = ContentCookRegistry::GetInstance(),
                                                                                 const ContentRootRegistry& roots = ContentRootRegistry::GetInstance(),
                                                                                 const EditableConfigRegistry& editable = EditableConfigRegistry::GetInstance());

        /// The object of the root's own fields (its factory lists stay empty in it); null when the root has lists only
        [[nodiscard]] const Object* GetRoot() const {
            return _root ? &*_root : nullptr;
        }

        [[nodiscard]] const Vector<List>& GetLists() const {
            return _lists;
        }

        /**
         * @brief Records the edits from now on as steps of @p history, which outlives the document; null records none
         *
         * What `NoteChange` finds changed since the last note is one step; the changes of one object share a merge target, so the
         * notes of a gesture make one step. `SetEnabled` and `ChangeType` push a step of their own. The history applies nothing by
         * itself: step it with `ApplyEdit`.
         */
        void SetHistory(CommandHistory* history);

        /**
         * @brief Brings what @p command names to @p side, recording nothing
         *
         * False when its object is gone or of another type, or a value is refused. A change of type makes the element anew from its
         * element of the DOM, as that is now, and loads the held fields over it: when it cannot be read as that type any more (a save
         * since may have changed it), the element stays.
         */
        [[nodiscard]] bool ApplyEdit(const ConfigEditCommand& command, EditSide side);

        /**
         * @brief Puts a new element of @p type into the list @p list at @p at (at most the size), as one step
         *
         * The element is what an empty node of that type loads as, with @p data (the reader's current scope: `enabled`, then the fields, a key left out
         * the default) read over it when given. The DOM is not touched before `Apply`, which writes the element's node at its place among the others.
         * The error is why it cannot be made: a type the list does not offer, or the first error of the read; the document is then as it was.
         */
        std::expected<void, String> InsertElement(size_t list, size_t at, const TypeInfo& type, IDeserializer* data = nullptr);

        /// Takes the element at @p at out of the list @p list as one step; `Apply` removes its node. A position past the last element is a no-op
        void RemoveElement(size_t list, size_t at);

        /// Sets whether the element is enabled; for an element without @ref Element::hasEnabledField
        void SetEnabled(size_t list, size_t element, bool enabled);

        /**
         * @brief Makes the element an object of @p type, one of the list's `types`, read from the same DOM element
         *
         * The edits of the old object are gone. An error (the new type cannot read what the element holds) leaves the element as it
         * was. Not while a visitor walks the element's object, which this destroys.
         */
        std::expected<void, String> ChangeType(size_t list, size_t element, const TypeInfo& type);

        /// A new object of the type of @p object (a root or an element of this document) with every field at its default: a place to read a value into before the object itself is touched
        [[nodiscard]] OwnedObject MakeLike(const Object& object) const;

        /**
         * @brief Replaces @p field of @p object by what @p text, written by the `save` of that field, holds, as an undo does: under the document's link scope
         *
         * False, with the field as it was, when the text is refused. Records nothing: `NoteChange` after it makes the step.
         */
        [[nodiscard]] bool LoadField(const Object& object, const FieldDesc& field, const String& text);

        /**
         * @brief Reads @p field of @p object from @p data as a value of this document: a `from` or an `expr` links against the declarations it holds now
         *
         * The refusals of the value stay in @p data. The error here is a declaration that cannot be declared, and nothing is then read.
         */
        [[nodiscard]] std::expected<void, String> ReadField(const TypedRef& object, const FieldRef& field, IDeserializer& data) const;

        /**
         * @brief Whether the document can still be read once its declaration @p declaration is what @p replacement, another object of the root's type, holds
         *
         * Reads what a save would then write, as `Open` reads a file, every element of every list included; the held objects and the DOM stay as they are. The error
         * names the object and the value that no longer reads.
         */
        [[nodiscard]] std::expected<void, String> CheckValues(const FieldDesc& declaration, const TypedRef& replacement) const;

        /// Records the edit and compares every object with its load again: after an edit, not once a frame (it serializes them all)
        void NoteChange();

        /// Whether a save would change the DOM, as of the last change noted: an edit undone is no change
        [[nodiscard]] bool IsDirty() const {
            return _dirty;
        }

        /// Writes into the DOM what differs from it, object by object; the rest of the document stays as written. Not dirty after
        void Apply();

    private:
        ReflectedConfigDocument() = default;

        /// The element @p node as a new object of @p type
        static std::expected<Element, String> LoadElement(pugi::xml_node node, const TypeInfo& type);
        /// `LoadElement`, and for an element of @p list that has no node (inserted or brought back, not saved since) what an empty one of @p type loads as
        static std::expected<Element, String> LoadElementOrEmpty(const List& list, pugi::xml_node node, const TypeInfo& type);

        /// Gives the open `ValueLinkScope` the `<context>` and `<formulas>` the document holds now, reading no value
        [[nodiscard]] std::expected<void, String> DeclareContext() const;

        /// Pushes what changed since the last capture as one step; nothing without a history
        void RecordFields();
        void RecordFields(Object& object, const ConfigObjectAddress& address, EditStep& step);
        void Capture(Object& object);
        /// The object as a label of a step names it
        [[nodiscard]] String NameOf(const ConfigObjectAddress& address) const;

        /// The element at @p address that is an object of @p type, or null
        [[nodiscard]] Element* FindElement(const ConfigObjectAddress& address, const TypeInfo& type);
        [[nodiscard]] bool ApplyFields(const ConfigFieldsCommand& command, EditSide side);
        [[nodiscard]] bool ApplyEnabled(const ConfigEnabledCommand& command, EditSide side);
        [[nodiscard]] bool ApplyType(const ConfigTypeCommand& command, EditSide side);
        [[nodiscard]] bool ApplyList(const ConfigListCommand& command, EditSide side);

        /// An element of @p type that is what an empty node of it loads as, with no node of its own
        [[nodiscard]] std::expected<Element, String> MakeElement(const List& list, const TypeInfo& type, IDeserializer* data);
        /// Puts @p state back as the element @p id at @p at: from its own node when that is still in the DOM, else as a new one
        [[nodiscard]] bool RestoreElement(size_t list, size_t at, uint32_t id, const ConfigElementState& state);
        /// Takes the element out of the vector and leaves its node to the next `Apply`
        void EraseElement(size_t list, size_t at);
        /// The node of the element at @p at of @p list, made in the DOM next to its neighbours'
        [[nodiscard]] static pugi::xml_node MakeNode(List& list, size_t at);
        void UpdateDirty();

        String _stem;
        MakeRootFunction* _makeRoot = nullptr;
        Vector<EditableListElement> _listElements;  // what the file calls the elements of lists of the root, from its `EditableConfig`
        Optional<Object> _root;
        Vector<List> _lists;
        ReflectedFieldLayouts _layouts;  // of the captured states
        CommandHistory* _history = nullptr;
        uint32_t _nextId = 0;  // of the elements
        bool _dirty = false;
    };

}  // namespace BECore
