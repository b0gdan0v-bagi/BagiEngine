#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Utils/FunctionRef.h>

namespace BECore {

    class ConfigManager;
    class FileSystem;
    class IPropertyVisitor;
    class TextureLibrary;
    struct TextSettings;

    /// What references are checked against. A null member leaves out the checks that need it, which the caller reports
    struct ContentReferenceSources {
        const FileSystem* files = nullptr;
        const TextureLibrary* library = nullptr;
        /// The families of a `drawer(fontFamily)` field
        const TextSettings* text = nullptr;
        /// The configs a `drawer(config)` field names
        const ConfigManager* configs = nullptr;
    };

    /// Whether @p virtualPath names a file of @p files; a `config/X.xml` is there as its cooked `config/X.bin` too
    [[nodiscard]] bool ContentFileExists(const FileSystem& files, StringView virtualPath);

    /// A broken reference: the property path of the field below the visited object, and what is wrong with it
    using BrokenReferenceFn = FunctionRef<void(StringView field, StringView message)>;

    /**
     * @brief Calls @p report for every broken reference of one reflected object: a sprite name of a `drawer(sprite)` field, a family of a
     * `drawer(fontFamily)` field, a config of a `drawer(config)` field and a file of an `asset(<Kind>)` field or of an asset reference, at any depth
     * (`.claude/rules/control-validate-api.md`)
     *
     * @param visit Gives the visitor to the `AcceptPropertyVisitor` of the object, which is only read
     */
    void FindBrokenReferences(FunctionRef<void(IPropertyVisitor&)> visit, const ContentReferenceSources& sources, BrokenReferenceFn report);

    /// Calls @p report for every sprite of @p library whose texture file, or the file a packed sprite came from, is not in @p files; the field is the
    /// path the `doc_*` methods give it in `library:sprites`
    void FindMissingSpriteFiles(const TextureLibrary& library, const FileSystem& files, BrokenReferenceFn report);

}  // namespace BECore
