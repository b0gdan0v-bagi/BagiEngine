#include "XmlDocument.h"

#include <BECore/Config/StringXmlWriter.h>
#include <BECore/Config/XmlDepth.h>
#include <BECore/Config/XmlLayoutMerge.h>
#include <BECore/File/File.h>
#include <BECore/Memory/ScratchArena.h>
#include <BECore/Reflection/ReaderLimits.h>
#include <BECore/Text/Utf8.h>

namespace BECore {

    namespace {

        /// Comments and the declaration stay in the document, so a save writes them back
        constexpr unsigned kParseFlags = pugi::parse_default | pugi::parse_comments | pugi::parse_declaration;

        /// No `format_indent_attributes` (one line per element) and no declaration the file did not have
        constexpr unsigned kWriteFlags = pugi::format_indent | pugi::format_no_declaration;

        constexpr const char* kIndent = "  ";

        /// An on-disk config bigger than this is read into a heap block: the chunks of a scratch arena stay allocated after the scope, and a
        /// thread must not keep one the size of the biggest file it ever saved over (ConfigManager's bound for its reads)
        constexpr size_t kMaxScratchSaveBytes = 256 * 1024;

        bool StartsWithByteOrderMark(StringView text) {
            return Utf8::WithoutByteOrderMark(text).size() != text.size();
        }

        /// The canonical text of @p document, the one every save without a layout to keep writes
        String SerializeCanonical(const pugi::xml_document& document, bool withByteOrderMark, size_t sizeHint = 0) {
            StringXmlWriter writer(sizeHint);
            document.save(writer, kIndent, kWriteFlags | (withByteOrderMark ? pugi::format_write_bom : 0u), pugi::encoding_utf8);
            return eastl::move(writer.text);
        }

        /// @p updated laid out like @p onDisk, or nothing when that is not possible or does not give the same document
        ///
        /// The merge only moves lines, so the check is made on the document: the laid-out text must parse to what @p updated
        /// serializes to, and a mistake of the merge costs the layout, never the content.
        Optional<String> LayOutLikeFile(StringView onDisk, StringView updated) {
            pugi::xml_document diskDocument;
            // The indented writer takes time square in the depth, and the merge serializes the file's own document
            if (!diskDocument.load_buffer(onDisk.data(), onDisk.size(), kParseFlags, pugi::encoding_utf8) || FindTooDeepElement(diskDocument)) {
                return std::nullopt;
            }
            // The canonical text of a hand-laid file is about its size: one reserve instead of growth by doubling
            const String baseline = SerializeCanonical(diskDocument, false, onDisk.size());
            Optional<String> merged = MergeXmlLayout(onDisk, baseline, updated);
            if (!merged) {
                return std::nullopt;
            }

            pugi::xml_document mergedDocument;
            if (!mergedDocument.load_buffer(merged->data(), merged->size(), kParseFlags, pugi::encoding_utf8) || SerializeCanonical(mergedDocument, false, updated.size()) != updated) {
                LOG_DEBUG("XmlDocument: the merged layout does not give the document, the canonical text is written");
                return std::nullopt;
            }
            return merged;
        }

    }  // namespace

    size_t XmlDocument::CanonicalSize(pugi::xml_node node) {
        struct CountingWriter : pugi::xml_writer {
            size_t bytes = 0;

            void write(const void* /*data*/, size_t size) override {
                bytes += size;
            }
        } writer;
        node.root().print(writer, kIndent, kWriteFlags, pugi::encoding_utf8);
        return writer.bytes;
    }

    Optional<String> XmlDocument::ReadFileBytes(const Path& path) {
        auto text = ReadTextFile(path, ReaderLimits::kMaxXmlDocumentBytes);
        if (!text) {
            return std::nullopt;
        }
        return eastl::move(*text);
    }

    Optional<StringView> XmlDocument::ReadFileInto(const Path& path, LinearArena& arena, size_t maxBytes) {
        auto file = File::Open(path, FileMode::Read);
        if (!file) {
            return std::nullopt;
        }
        const auto size = file->Size();
        // The size of a file is untrusted: it is checked before the arena is asked for it
        if (!size || *size > std::min<uint64_t>(maxBytes, ReaderLimits::kMaxXmlDocumentBytes)) {
            return std::nullopt;
        }
        char* bytes = arena.Allocate<char>(static_cast<size_t>(*size));
        const auto read = file->Read(bytes, static_cast<size_t>(*size));
        if (!read || *read != *size) {
            return std::nullopt;
        }
        return StringView{bytes, static_cast<size_t>(*size)};
    }

    bool XmlDocument::LoadFromFile(const Path& filepath) {
        _refusal.clear();
        // One read, into the block the document parses in place: a file that cannot be opened (missing, a folder) or is over the
        // limit does not load, and the byte-order mark and the lines come from the same bytes the parser sees
        auto file = File::Open(filepath, FileMode::Read);
        if (!file) {
            return false;
        }
        const auto fileSize = file->Size();
        // The size of a file is untrusted: it is checked before the block is asked for
        if (!fileSize) {
            return false;
        }
        if (*fileSize > ReaderLimits::kMaxXmlDocumentBytes) {
            Clear();
            _refusal = Format("the file is {} bytes, over the {} of an XML document", *fileSize, ReaderLimits::kMaxXmlDocumentBytes);
            LOG_ERROR("XmlDocument: '{}' is not loaded: {}", filepath.View(), _refusal);
            return false;
        }
        const size_t size = static_cast<size_t>(*fileSize);
        char* data = static_cast<char*>(pugi::get_memory_allocation_function()(size + 1));
        if (data == nullptr) {
            return false;
        }
        if (size != 0) {
            const auto read = file->Read(data, size);
            if (!read || *read != size) {
                pugi::get_memory_deallocation_function()(data);
                return false;
            }
        }
        data[size] = '\0';

        const StringView text(data, size);
        _lines.Assign(text);
        const bool startsWithMark = StartsWithByteOrderMark(text);
        const bool loaded = FinishLoad(LoadXmlKeepingOuterTextInPlace(_doc, data, size, pugi::encoding_auto, kParseFlags), startsWithMark);
        if (!_refusal.empty()) {
            LOG_ERROR("XmlDocument: '{}' is not loaded: {}", filepath.View(), _refusal);
        }
        return loaded;
    }

    bool XmlDocument::LoadFromString(StringView xmlContent) {
        _refusal.clear();
        if (xmlContent.empty()) {
            return false;
        }

        _lines.Assign(xmlContent);
        const bool startsWithMark = StartsWithByteOrderMark(xmlContent);
        // A StringView is not NUL-terminated: load_string(data()) would read past its end
        return FinishLoad(LoadXmlKeepingOuterText(_doc, xmlContent.data(), xmlContent.size(), pugi::encoding_utf8, kParseFlags), startsWithMark);
    }

    bool XmlDocument::FinishLoad(const pugi::xml_parse_result& result, bool startsWithByteOrderMark) {
        // The text a fragment keeps is no document without an element
        if (result.status == pugi::status_no_document_element) {
            _doc.reset();
        }
        // The offsets of a text of another encoding are those of its conversion
        if (!result || result.encoding != pugi::encoding_utf8) {
            _lines.Clear();
        }
        // Refused here, before anything edits the document: pugixml removes a subtree recursively (XmlDepth.h)
        if (result) {
            if (const pugi::xml_node tooDeep = FindTooDeepElement(_doc)) {
                const int32_t line = _lines.LineOf(tooDeep);
                Clear();
                _refusal = Format("line {} is nested deeper than {} elements", line, ReaderLimits::kMaxXmlNesting);
                return false;
            }
        }
        _hasByteOrderMark = result && startsWithByteOrderMark;
        return result;
    }

    void XmlDocument::LoadFromNode(pugi::xml_node root) {
        Clear();
        _doc.append_copy(root);
    }

    String XmlDocument::ToText() const {
        return SerializeCanonical(_doc, _hasByteOrderMark);
    }

    bool XmlDocument::SaveToFile(const Path& filepath, String* written) const {
        // The text stays on the heap, as it outlives the scratch scope. It is reserved like the file that is there: a hand-laid file is about as
        // long as its canonical text, so a save grows it rarely
        String text;

        // The DOM wins over the file: what is on disk only lends its layout (blank lines, indentation). LayOutLikeFile keeps its two pugixml
        // documents and its canonical texts on the heap (pugixml's allocator, and Strings the comparison with the DOM needs)
        {
            ScratchScope scratch;
            const auto read = ReadFileBytesScratch(filepath, scratch.GetArena(), kMaxScratchSaveBytes, ReaderLimits::kMaxXmlDocumentBytes);
            const Span<const uint8_t> bytes = read ? read->Bytes() : Span<const uint8_t>{};
            const StringView onDisk(reinterpret_cast<const char*>(bytes.data()), bytes.size());
            text = SerializeCanonical(_doc, _hasByteOrderMark, onDisk.size());
            if (read) {
                const StringView updatedBody = Utf8::WithoutByteOrderMark(text);
                const size_t markSize = text.size() - updatedBody.size();
                if (const Optional<String> laidOut = LayOutLikeFile(Utf8::WithoutByteOrderMark(onDisk), updatedBody)) {
                    text.resize(markSize);
                    text.append(laidOut->data(), laidOut->size());
                }
                if (onDisk == StringView(text)) {
                    if (written != nullptr) {
                        *written = std::move(text);
                    }
                    return true;
                }
            }
        }

        // A file over the limit would be refused by the next load
        if (text.size() > ReaderLimits::kMaxXmlDocumentBytes) {
            LOG_ERROR("XmlDocument: '{}' is not saved: {} bytes are over the {} of an XML document", filepath.View(), text.size(), ReaderLimits::kMaxXmlDocumentBytes);
            return false;
        }

        if (!WriteFileAtomicallyThroughLink(filepath, StringView(text))) {
            return false;
        }
        if (written != nullptr) {
            *written = std::move(text);
        }
        return true;
    }

    XmlNode XmlDocument::GetRoot() const {
        if (!_doc) {
            return {};
        }
        // The first child may be the declaration or a comment
        return XmlNode{_doc.document_element()};
    }

    void XmlDocument::Clear() {
        _doc.reset();
        _lines.Clear();
        _refusal.clear();
        _hasByteOrderMark = false;
    }

    bool XmlDocument::IsLoaded() const {
        return !_doc.empty();
    }

}  // namespace BECore
