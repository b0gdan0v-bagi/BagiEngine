#pragma once

#include <BECore/Config/XmlLineIndex.h>
#include <BECore/File/Path.h>
#include <BECore/Memory/LinearArena.h>
#include <BECore/RefCounted/RefCounted.h>
#include <BECore/Types/Types.h>
#include <pugixml.hpp>

namespace BECore {

    class XmlNode;

    /**
     * @brief Owns a pugi::xml_document; every XmlNode taken from it is valid only while the document lives
     *
     * A load keeps the text outside the root element and a second root in the document, so a read of strict layout
     * (IDeserializer::SetStrictLayout) sees them, and a save writes them back.
     */
    class XmlDocument : public RefCountedAtomic {
    public:
        XmlDocument() = default;
        ~XmlDocument() = default;

        /// The bytes of the file at @p path, or nothing when it is not a regular file, is bigger than the limit of an XML document or cannot be read
        static Optional<String> ReadFileBytes(const Path& path);

        /**
         * @brief ReadFileBytes into @p arena: a view of the file's bytes (valid until the arena is rewound or reset), no heap block
         *
         * The same checks, and nothing when the file is bigger than @p maxBytes (at most the limit of an XML document): a caller that
         * reads in a scratch scope keeps its big files out of the arena, whose chunks stay allocated after a rewind.
         */
        static Optional<StringView> ReadFileInto(const Path& path, LinearArena& arena, size_t maxBytes);

        /// @return false when the file is missing, is not a regular file, does not parse or is refused (GetRefusal(), then logged with the path)
        bool LoadFromFile(const Path& filepath);

        /// @return false for an empty string, one that does not parse and one that is refused (GetRefusal())
        bool LoadFromString(StringView xmlContent);

        /**
         * @brief Why the last load was refused beyond a parse error, or empty
         *
         * A text nested deeper than ReaderLimits::kMaxXmlNesting elements (both loads; the reason names the line) and a file over
         * ReaderLimits::kMaxXmlDocumentBytes (LoadFromFile). The document is then empty.
         */
        [[nodiscard]] StringView GetRefusal() const {
            return _refusal;
        }

        /// Makes the document a copy of the element @p root and what is below it, as its document element; the source is not changed
        void LoadFromNode(pugi::xml_node root);

        /// The bytes of ToText() of the whole document that holds @p node, give or take the declaration; nothing is allocated
        [[nodiscard]] static size_t CanonicalSize(pugi::xml_node node);

        /// The text SaveToFile writes for the document when no file lends it a layout; LoadFromString reads it back
        [[nodiscard]] String ToText() const;

        /**
         * @brief Creates the missing parent folders and replaces the file by the document, laid out like the file that is there
         *
         * The text is the document's, two-space indentation and every attribute of an element on one line; when the file
         * already exists the lines the edit did not touch keep its layout (blank lines, indentation) through MergeXmlLayout,
         * and the merge is checked: a text that does not parse to the document is not written. A file that cannot carry the
         * layout (quote style, `<a/>` forms, wrapped attributes, a carriage return, one that does not parse) is replaced by the canonical
         * text, which a later save then keeps. The file is not touched when the text is the one it holds.
         *
         * The comments and the XML declaration the file had are kept (they are nodes of the document), a declaration it did not
         * have is not added, and a UTF-8 byte order mark the document started with is written again. What is on disk never
         * wins over the document: a change made to the file after the load is overwritten.
         *
         * The write is WriteFileAtomically, so a failed save leaves the old file; the file that replaces it has the default permissions.
         * A symbolic link is followed and stays: the file it names is replaced.
         * @param written gets, on success, the text the file holds now
         * @return false when the file cannot be written, the text is over ReaderLimits::kMaxXmlDocumentBytes, or @p filepath is a link that leads nowhere
         */
        bool SaveToFile(const Path& filepath, String* written = nullptr) const;

        /// The root element of the document (the comments and the declaration before it are not the root), or an empty node
        XmlNode GetRoot() const;

        /// The lines of the text the last load parsed, not those of a later save. Every line is 0 after LoadFromNode and for a text that is not UTF-8
        [[nodiscard]] const XmlLineIndex& GetLines() const {
            return _lines;
        }

        void Clear();

        bool IsLoaded() const;

    private:
        /// What both Load functions that parse keep of the @p result of their parse; the lines of the text are assigned before it
        bool FinishLoad(const pugi::xml_parse_result& result, bool startsWithByteOrderMark);

        pugi::xml_document _doc;
        XmlLineIndex _lines;
        String _refusal;
        bool _hasByteOrderMark = false;
    };

}  // namespace BECore
