#pragma once

#include <BECore/Cook/ContentCooker.h>
#include <BECore/Cook/ContentRoot.h>
#include <BECore/Edit/CommandHistory.h>
#include <BECore/Edit/ReflectedEditState.h>
#include <BECore/Reflection/TypeInfo.h>
#include <BECore/Reflection/XmlSerializer.h>
#include <BECore/Types/Types.h>
#include <Widgets/ConfigEditor/ConfigEditCommands.h>
#include <cstddef>
#include <expected>
#include <pugixml.hpp>

namespace BECore {

    /**
     * @brief A config opened as live reflected objects over its XML document, and the writer of their changes back into it
     *
     * A config opens so when its stem has a cooker that makes its root object (`CookableConfig`). It is read as the cook reads it
     * (strict values, a `ValueLinkScope` of the stem), and the elements of the root's factory lists are objects of their own,
     * disabled ones included.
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
        };

        /// A factory list of the root
        struct List {
            StringView name;         ///< The field of the root, also the element of the document that holds the list
            StringView elementName;  ///< The elements of it the loader reads
            const TypeInfo* base = nullptr;
            Vector<const TypeInfo*> types;  ///< What an element can be, sorted by name
            Vector<Element> elements;       ///< In the order of the document
        };

        /**
         * @brief Opens the config of stem @p stem whose root element is @p root
         *
         * A name that @p registry has no cooker for may be a document of a content root (`<root>/<type folder>/<id>`, `ContentRootRegistry::FindDocument`):
         * then @p root is its `<asset>` element and the object is the element of the folder's type inside the part the root names, which
         * the edits write back into; the other parts and the comments of the document stay as written.
         *
         * The error is why the config cannot be edited as objects: no reflected type for the stem, a type this document cannot hold,
         * a content document without its object, or the first error of the read (an unknown or missing `type`, a malformed value).
         * Unknown keys are no error.
         */
        [[nodiscard]] static std::expected<ReflectedConfigDocument, String> Open(StringView stem, pugi::xml_node root, const ContentCookRegistry& registry = ContentCookRegistry::GetInstance(),
                                                                                 const ContentRootRegistry& roots = ContentRootRegistry::GetInstance());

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

        /// Gives the open `ValueLinkScope` the `<context>` the values of the document may name, by reading the root again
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
        void UpdateDirty();

        String _stem;
        MakeRootFunction* _makeRoot = nullptr;
        Optional<Object> _root;
        Vector<List> _lists;
        ReflectedFieldLayouts _layouts;  // of the captured states
        CommandHistory* _history = nullptr;
        bool _dirty = false;
    };

}  // namespace BECore
