#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <BECore/Utils/MoveOnlyFunction.h>
#include <cstdint>

namespace BECore {

    struct XmlShapeElement;

    /// How the text of an attribute is read: `Text` as it is, a number by the whole text (decimal, no space, no leading `+`)
    CORE_ENUM(XmlAttributeKind, uint8_t, Text, Integer, Unsigned)

    namespace XmlShapeLimits {

        /// Bytes of one text attribute written by a client; a file is not held to it, as its reader is not
        inline constexpr size_t kMaxTextBytes = 16 * 1024;

        /// Elements of one list put or read from a client's JSON
        inline constexpr size_t kMaxListElements = 65536;

    }  // namespace XmlShapeLimits

    /// The values a number attribute may take, both bounds included
    struct XmlShapeRange {
        int64_t min = 0;
        int64_t max = 0;
    };

    /// One attribute of an element of a file; @ref name is a view of a NUL-terminated literal
    struct XmlShapeAttribute {
        StringView name;
        XmlAttributeKind kind = XmlAttributeKind::Text;
        /// A new element needs it and the document's check asks for it; a file without it still opens
        bool required = false;
        /// Reads, and a write is refused: a value that a save stamps
        bool readOnly = false;
        Optional<XmlShapeRange> range;  ///< For a number: a value outside is `out_of_range`; a file's value is the check's to report
    };

    struct XmlShape;

    /// A list of elements of one name below an element: a run of siblings, in a wrapper element or not
    struct XmlShapeList {
        StringView name;                  ///< On the wire and in a path
        StringView element;               ///< What the file calls an element of the list
        StringView wrapper;               ///< The element that holds the elements in the file, or empty when they are children of the owner itself
        const XmlShape* shape = nullptr;  ///< The attributes and lists of one element; outlives the list
    };

    /**
     * @brief What a hand-read XML file holds as data: the attributes and the lists of an element, nested
     *
     * A declared description, not a reflected type: the flat lists of `TextConfig.xml` and `UIStrings.xml` (`<family><face/></family>`) are not a
     * field a reflected `Vector` can mirror. An attribute or an element the shape does not name is not in the document and stays in the file
     * (`Cook/CLAUDE.md`, "Editable configs"). Names are views of literals; a shape that another shape or the registry points to outlives them.
     */
    struct XmlShape {
        Vector<XmlShapeAttribute> attributes;
        Vector<XmlShapeList> lists;

        /// The index of the attribute or the list called @p name
        [[nodiscard]] Optional<size_t> FindAttribute(StringView name) const;
        [[nodiscard]] Optional<size_t> FindList(StringView name) const;
    };

    /// The reasons a document of a shape must not be saved, as "where: what"; empty when it may. Its argument is the root element of the file
    using XmlShapeCheck = MoveOnlyFunction<Vector<String>(const XmlShapeElement& root)>;

    /// What a document may be saved with and should not keep: where, as the path `doc_get` takes, and what
    struct XmlShapeWarning {
        String field;
        String message;
    };

    /// The warnings of a document of a shape: `content_validate` asks for them, a save does not. Its argument is the root element of the file
    using XmlShapeWarningCheck = MoveOnlyFunction<Vector<XmlShapeWarning>(const XmlShapeElement& root)>;

    /// What a registrar names of a file, and an entry of the registry: where it lives, its root element, its shape and its checks. The strings
    /// are views of literals, the shape outlives it
    struct XmlShapedConfigEntry {
        StringView stem;         ///< The stem of a file of the `config` mount (`TextConfig` for `config/TextConfig.xml`)
        StringView projectFile;  ///< Or a file of the project folder (`project.xml`); one of the two
        StringView rootElement;  ///< The name of the document element; a file with another one is not editable
        const XmlShape* shape = nullptr;
        XmlShapeCheck check;
        StringView saveNote;  ///< A line every save of the file adds to the notes it answers (what a save does not do: reload a running game), or empty
        XmlShapeWarningCheck warnings;
        StringView newText;      ///< What `create` writes as a new file of the stem, or empty when it makes none
        StringView noNewReason;  ///< Why `create` makes none and what does, for an entry without `newText`
    };

    /**
     * @brief The hand-read configs that are edited as a shape (`Widgets/XmlShapeDocument`), by the file they live in
     *
     * Independent of `EditableConfigRegistry`: a file that a reflected type mirrors is a document of that, and these are not reflected types.
     * The built-in shapes are added by the source that serves them, not by static registrars (a test executable that links `BECore` as a library
     * drops an object nothing names); a game's own shape is a registrar in its executable. The constructor is public so that a test has a
     * registry of its own.
     */
    class XmlShapeRegistry {
    public:
        XmlShapeRegistry() = default;
        XmlShapeRegistry(const XmlShapeRegistry&) = delete;
        XmlShapeRegistry& operator=(const XmlShapeRegistry&) = delete;

        static XmlShapeRegistry& GetInstance();

        /// Adds @p entry; one that names no file or no shape, or a file that is taken, is a programming error (`ASSERT`), and the first stays
        void Register(XmlShapedConfigEntry entry);

        /// The entry of the file `config/<stem>.xml`, or null; an entry never moves, so a document may keep it
        [[nodiscard]] const XmlShapedConfigEntry* FindByStem(StringView stem) const;

        /// The entry of the project file @p name, or null; as FindByStem()
        [[nodiscard]] const XmlShapedConfigEntry* FindByFile(StringView name) const;

        /// Every entry, in the order they were registered
        [[nodiscard]] const Vector<UniquePtr<XmlShapedConfigEntry>>& GetEntries() const {
            return _entries;
        }

    private:
        Vector<UniquePtr<XmlShapedConfigEntry>> _entries;
    };

    /// A registrar object (namespace scope, in the module that owns the file): `XmlShapedConfig registrar{{.stem = "Stem", .rootElement = "Root", .shape = &kShape}};`
    class XmlShapedConfig {
    public:
        explicit XmlShapedConfig(XmlShapedConfigEntry entry, XmlShapeRegistry& registry = XmlShapeRegistry::GetInstance()) {
            registry.Register(eastl::move(entry));
        }
    };

}  // namespace BECore
