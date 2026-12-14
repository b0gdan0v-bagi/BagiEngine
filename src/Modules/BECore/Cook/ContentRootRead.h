#pragma once

#include <BECore/Cook/ContentRoot.h>
#include <BECore/File/Path.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/Reflection/IDeserializer.h>
#include <BECore/Types/Types.h>
#include <expected>

namespace BECore {

    /**
     * @brief A reader positioned inside the object of one document, with everything it borrows (the XML document, the line index, the
     *        binary content)
     *
     * Read the object with its own `Deserialize(Reader())`, then `Finish`. Not copyable; a move keeps what the reader borrows in place.
     */
    class ContentDocumentReader {
    public:
        ContentDocumentReader(ContentDocumentReader&&) noexcept;
        ContentDocumentReader& operator=(ContentDocumentReader&&) noexcept;
        ContentDocumentReader(const ContentDocumentReader&) = delete;
        ContentDocumentReader& operator=(const ContentDocumentReader&) = delete;
        ~ContentDocumentReader();

        /// The reader of the object: an XML reader with the strictness of a content root, or a binary one at the root scope of a stamped file
        [[nodiscard]] IDeserializer& Reader();

        /**
         * @brief Leaves the object and the part of an XML document and finishes the load, then appends to @p findings every error and warning
         *        of the reader that @p findings does not hold yet
         *
         * What a scope finds when it closes (an unknown key, a second object of the part, a repeated element) is known only now, so a read is
         * clean only after this call. A cook function has appended what it saw before; the findings of a loader that has none start empty.
         * Call it once, after the object is read.
         */
        void Finish(Vector<String>& findings);

    private:
        struct State;

        explicit ContentDocumentReader(UniquePtr<State> state);

        friend std::expected<ContentDocumentReader, String> OpenContentXml(const ContentRoot&, const ContentRootFolder&, StringView, StringView);
        friend std::expected<ContentDocumentReader, String> OpenContentBinary(const Path&, const ContentRootFolder&);

        UniquePtr<State> _state;
    };

    /**
     * @brief Opens the text of the document @p name of the type folder @p folder of @p root as XML (the source form)
     *
     * Pure text: no file system and no engine service, so a game's reader of its own content calls it. The root element must be `<asset>`;
     * the part `root.part` and one object named by the folder's type must be there. The reader is strict in layout and in values, reports
     * under `DiagnosticsMode::Error`, and its purpose filter is the part's. The other parts are known and never entered (asked for with
     * `HasKey`, so a second one is still a finding of `Finish`).
     *
     * @param name The id of the document, for the message
     * @return The reader, or one message that names the type, the document, the line and the path of the fault
     */
    [[nodiscard]] std::expected<ContentDocumentReader, String> OpenContentXml(const ContentRoot& root, const ContentRootFolder& folder, StringView name, StringView text);

    /**
     * @brief Opens the cooked file @p path (the stamp of the type of @p folder, `CookContent`'s output) as the loader of a release reads it
     *
     * Refused, with the message of the loader, for a damaged or truncated file, a layout hash of other types than this program's and a
     * stamp of another type than the folder's.
     */
    [[nodiscard]] std::expected<ContentDocumentReader, String> OpenContentBinary(const Path& path, const ContentRootFolder& folder);

    /// One document of a root as the layers of its mount resolve it
    struct ContentRootDocument {
        String virtualPath;  ///< `<mount>/<folder>/<type folder>/<name><suffix>` of the form that wins, the file a layer holds
        Path realPath;
        size_t layer = 0;      ///< Position among `GetMountLayers(root.mount)`, 0 the lowest
        size_t typeIndex = 0;  ///< Of `ContentRoot::types`
        String name;           ///< `ContentPathClass::name`
        bool binary = false;   ///< The cooked form; else the XML
    };

    /// The documents of a root and what the layers refuse
    struct ContentRootListing {
        Vector<ContentRootDocument> documents;  ///< Sorted by `PathCompare` of `<type folder>/<name>`
        Vector<String> errors;                  ///< One message per refusal, naming the real path
    };

    /**
     * @brief The documents the layers of the mount of @p root resolve to
     *
     * Per type folder and name the upper layer wins, whatever the extension (a cooked layer in the place of a source one is the release's
     * shape). An XML and a cooked file of one name in **one** layer is an error and the name is absent from every layer, as for a config
     * (`ConfigManager`); a file with the document suffix outside a type folder is an error too, so the loader refuses what the cook
     * refuses. A hidden file, a `*.md` and any file without the suffix are not documents and are no error. A mount or folder that is not
     * there lists nothing.
     */
    [[nodiscard]] ContentRootListing ListContentRootDocuments(const FileSystem& fileSystem, const ContentRoot& root);

    /// Opens @p document of @p root by its form: `OpenContentBinary` for a cooked file, `OpenContentXml` over the file's text for a source one
    [[nodiscard]] std::expected<ContentDocumentReader, String> OpenContentRootDocument(const ContentRoot& root, const ContentRootDocument& document);

}  // namespace BECore
