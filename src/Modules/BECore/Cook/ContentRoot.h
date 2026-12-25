#pragma once

#include <BECore/Cook/ContentCooker.h>
#include <BECore/Reflection/ClassMeta.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <cstddef>

namespace BECore {

    /// The suffix of a document of a content root unless the root says another
    inline constexpr StringView kDefaultContentSuffix = ".asset.xml";

    /**
     * @brief One folder below a content root and the reflected type its documents hold
     *
     * `cooker.stem` is the folder name (what a `Value`'s `<context>` and a message call the document's type), `cooker.rootType` the type
     * a cooked file is stamped with. Build it with `ContentRootFolderOf<T>`; a hand-written cooker may be put in as it is. The strings are
     * literals: they outlive the registry.
     */
    struct ContentRootFolder {
        StringView folder;
        ContentCooker cooker;
    };

    /**
     * @brief A folder of a mount point whose files are documents of a game: `<mount>/<folder>/<type folder>/<name><suffix>`
     *
     * A document is `<asset><part><Type .../></part></asset>`; the type folder (the first folder below @p folder) says which `Type`, the
     * path below the type folder without the suffix is the id the others refer to it by. The cook, its verify, the loader (`ContentRootRead.h`) and the Config
     * Editor are all driven by this one description. The mount `config` is the config cook's and cannot be a root's.
     */
    struct ContentRoot {
        StringView name;                            ///< The name of the root; a config of the Config Editor is `<name>/<relative path>`
        StringView mount;                           ///< The mount point (`assets`)
        StringView folder;                          ///< The folder below the mount point (`content`), `/` separated
        StringView suffix = kDefaultContentSuffix;  ///< Ends in `.xml`; the cooked file has the same name with `.bin`
        AssetPurpose part = AssetPurpose::Sim;      ///< The part of the document that holds the object: the only one cooked and read
        Vector<ContentRootFolder> types;            ///< The folder-to-type map
    };

    /// A `ContentRootFolder` for the documents of the reflected type @p T in the folder @p folder; strict values, as a content root always reads
    template <typename T>
    ContentRootFolder ContentRootFolderOf(StringView folder) {
        return {folder, {folder, T::GetStaticTypeName(), &CookDetail::CookReflected<T>, &CookDetail::DescribeReflected<T>, true, &CookDetail::MakeRootObject<T>}};
    }

    /// `.asset.xml` gives `.asset.bin`; empty for a suffix that is not `.xml` after a name
    [[nodiscard]] String BinarySuffixOf(StringView suffix);

    /// What a path below a root's folder is
    CORE_ENUM(ContentPathKind, uint8_t,
              Xml,        ///< A document in the source form
              Binary,     ///< A cooked document
              Misplaced,  ///< It has the suffix of a document but is no document of the root (`reason` says why)
              Other       ///< No document: any other file, a hidden one
    )

    /// The answer of `ClassifyContentPath`
    struct ContentPathClass {
        ContentPathKind kind = ContentPathKind::Other;
        size_t typeIndex = 0;  ///< Of `ContentRoot::types`, for `Xml` and `Binary`
        String name;           ///< The path below the type folder without the suffix, `/` separated: the id of the document
        String reason;         ///< For `Misplaced` and a hidden file
    };

    /**
     * @brief What @p pathBelowFolder (`/` separated, relative to `ContentRoot::folder`) is: a document of a type folder, in the source or the cooked form
     *
     * Pure text: no file system. A file that has no document suffix is `Other`; so is a hidden one (a name that starts with a dot, at any
     * depth), which is no content. A file with the suffix directly in the folder, or in a folder no type names, is `Misplaced`: a typo in
     * a folder name must fail the cook and the load, not leave a document unread.
     */
    [[nodiscard]] ContentPathClass ClassifyContentPath(const ContentRoot& root, StringView pathBelowFolder);

    /// A document of a root named by its config name (`ContentRootRegistry::FindDocument`)
    struct ContentDocumentRef {
        const ContentRoot* root = nullptr;
        size_t typeIndex = 0;  ///< Of `ContentRoot::types`
        StringView id;         ///< `ContentPathClass::name`; a view into the name that was asked for
    };

    /**
     * @brief The content roots of the program, found by name
     *
     * Filled from namespace-scope registrars (`CookableContentRoot`), as `ContentCookRegistry`; the same linking rule applies (the library
     * that holds a registrar is linked whole). A read after `main` starts takes no lock. The constructor is public so that a test can use a
     * registry of its own.
     */
    class ContentRootRegistry {
    public:
        ContentRootRegistry() = default;
        ContentRootRegistry(const ContentRootRegistry&) = delete;
        ContentRootRegistry& operator=(const ContentRootRegistry&) = delete;

        static ContentRootRegistry& GetInstance();

        /**
         * @brief Adds @p root; a root that breaks one of the rules is a programming error (`ASSERT`) and the first one stays
         *
         * The rules: a name and a mount and a folder, each not empty; a name and a type folder of one root unique; a type folder is a single
         * folder name; the mount is not `config`; the part is not `Common`; the suffix ends in `.xml` and has a name before it.
         */
        void Register(const ContentRoot& root);

        /// The root named @p name, or null
        [[nodiscard]] const ContentRoot* Find(StringView name) const;

        /// Every root, in registration order
        [[nodiscard]] const Vector<ContentRoot>& All() const {
            return _roots;
        }

        /**
         * @brief The root, type folder and id of the config name @p configName (`<root>/<type folder>/<id>`, the name `ConfigManager::LoadContentRoots` gives
         *        a document), or nothing when no root and type folder of this registry make that name
         *
         * Pure text: it does not look for the file. The id is not empty.
         */
        [[nodiscard]] Optional<ContentDocumentRef> FindDocument(StringView configName) const;

    private:
        Vector<ContentRoot> _roots;
    };

    /// A registrar object (namespace scope, beside the types of the root) that registers @p root in @p registry
    class CookableContentRoot {
    public:
        explicit CookableContentRoot(const ContentRoot& root, ContentRootRegistry& registry = ContentRootRegistry::GetInstance()) {
            registry.Register(root);
        }
    };

}  // namespace BECore
