#pragma once

#include <BECore/Cook/ContentCooker.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/MoveOnlyFunction.h>

namespace BECore {

    /// The element a reflected `Vector` field of the root is spelled with in the file, where the file's own reader takes no other
    struct EditableListElement {
        StringView field;    ///< The field of the root's object, also the element that holds the list
        StringView element;  ///< What the elements of the list are called in the file
    };

    /// What a registrar names of a document: how it is found, and how the file spells what the reflected type writes as `item`
    struct EditableConfigNames {
        StringView stem;         ///< The file stem; empty for a document found by its root element alone
        StringView rootElement;  ///< The name of the document element, for a file of any stem
        Vector<EditableListElement> listElements;
        StringView createWord;  ///< The word of `doc_open {create}` for a new document found by its root element; a stem's document is made by `config`
        /// What `create` writes as a new file. Empty: a stem's document is the type at its defaults, one found by root element is not made
        StringView newText;
        StringView newStem;  ///< The stem suggested for a new document found by its root element
    };

    /**
     * @brief A config that the editor opens as a reflected type although no cooker claims it
     *
     * The strings are views of literals (a registrar's arguments): they outlive the registry.
     */
    struct EditableConfigEntry {
        StringView stem;
        StringView rootElement;
        StringView rootType;                   ///< The reflected type of the document element's contents
        MakeRootFunction* makeRoot = nullptr;  ///< An empty object of @ref rootType
        Vector<EditableListElement> listElements;
        StringView createWord;  ///< As `EditableConfigNames`
        StringView newText;
        StringView newStem;
    };

    /// The reasons a document of a root type must not be saved; empty when it may. The argument is the root object of that type
    using ConfigCheckFunction = MoveOnlyFunction<Vector<String>(const void* root)>;

    /// A check and the root type it is for
    struct ConfigCheckEntry {
        StringView rootType;
        ConfigCheckFunction check;
    };

    /**
     * @brief The configs a hand-written reader reads from XML that the editor opens as a reflected type, and the checks of document types
     *
     * Not a cook registration: a cooked `.bin` would replace the XML that the reader reads (`Cook/CLAUDE.md`, "Editable configs"). The
     * registry is independent of `ContentCookRegistry`; the editor asks the cookers first. Modules fill it from namespace-scope
     * registrars, so a library that holds one is linked whole. The constructor is public so that a test can use a registry of its own.
     */
    class EditableConfigRegistry {
    public:
        EditableConfigRegistry() = default;
        EditableConfigRegistry(const EditableConfigRegistry&) = delete;
        EditableConfigRegistry& operator=(const EditableConfigRegistry&) = delete;

        static EditableConfigRegistry& GetInstance();

        /// Adds @p entry; one that names neither a stem nor a root element, or a stem or a root element that is taken, is a programming error (`ASSERT`), and the first stays
        void Register(EditableConfigEntry entry);

        /// Adds the check of the document type @p rootType; a second one for a type is a programming error (`ASSERT`), and the first stays
        void RegisterCheck(StringView rootType, ConfigCheckFunction check);

        /// Every entry, in registration order
        [[nodiscard]] const Vector<EditableConfigEntry>& All() const {
            return _entries;
        }

        /// The entry of the file stem @p stem, or null; allocates nothing
        [[nodiscard]] const EditableConfigEntry* FindByStem(StringView stem) const;

        /// The entry of a document whose document element is @p rootElement, or null; allocates nothing
        [[nodiscard]] const EditableConfigEntry* FindByRootElement(StringView rootElement) const;

        /// The check of the root type @p rootType, or null
        [[nodiscard]] const ConfigCheckFunction* FindCheck(StringView rootType) const;

        /// What @p entry's file calls the elements of its field @p field; empty when the file's name is the reflected one
        [[nodiscard]] static StringView ListElementName(const EditableConfigEntry& entry, StringView field);

    private:
        Vector<EditableConfigEntry> _entries;
        Vector<ConfigCheckEntry> _checks;
    };

    /**
     * @brief A registrar object (namespace scope, in the module that owns the type) that lets the editor open a config as the reflected type @p T
     *
     * `EditableConfig<T> registrar{{.stem = "Stem"}};` or `{{.rootElement = "Root", .createWord = "root", .newText = "<Root/>"}}` (a document found by
     * its root element is made only with both). The file is read as the editor reads any config (strict values), and a list named in `listElements`
     * (`{{"presets", "preset"}}`) is saved with the element name of the file.
     * Registering claims that the file loads as @p T and saves unchanged, and that its hand-written reader reads what the editor writes.
     *
     * @tparam T A reflected type, a plain struct or `RefCounted`; its `GetStaticTypeName()` is the root type
     */
    template <typename T>
    class EditableConfig {
    public:
        explicit EditableConfig(EditableConfigNames names, EditableConfigRegistry& registry = EditableConfigRegistry::GetInstance()) {
            registry.Register({names.stem, names.rootElement, T::GetStaticTypeName(), &CookDetail::MakeRootObject<T>, eastl::move(names.listElements), names.createWord, names.newText, names.newStem});
        }
    };

    /// A registrar for the check of the document type @p T: it runs before a save and in `content_validate`, for every config that opens as @p T
    template <typename T>
    class ConfigCheck {
    public:
        using Check = Vector<String> (*)(const T& root);

        explicit ConfigCheck(Check check, EditableConfigRegistry& registry = EditableConfigRegistry::GetInstance()) {
            registry.RegisterCheck(T::GetStaticTypeName(), [check](const void* root) { return check(*static_cast<const T*>(root)); });
        }
    };

}  // namespace BECore
