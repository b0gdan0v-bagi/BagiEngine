#include "ContentRootRead.h"

#include <BECore/Config/XmlLineIndex.h>
#include <BECore/Cook/ContentCook.h>
#include <BECore/File/File.h>
#include <BECore/Reflection/BinaryContent.h>
#include <BECore/Reflection/BinaryDeserializer.h>
#include <BECore/Reflection/ReaderLimits.h>
#include <BECore/Reflection/SchemaHash.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Resource/AssetParts.h>

namespace BECore {

    struct ContentDocumentReader::State {
        // The reader borrows the document and the line index, so they are declared first and destroyed last
        pugi::xml_document xml;
        XmlLineIndex lines;
        BinaryContent content;
        UniquePtr<XmlDeserializer> xmlReader;
        UniquePtr<BinaryDeserializer> binaryReader;
        size_t enteredScopes = 0;  ///< The part and the object of an XML document, closed by `Finish`
    };

    ContentDocumentReader::ContentDocumentReader(UniquePtr<State> state) : _state(eastl::move(state)) {}

    ContentDocumentReader::ContentDocumentReader(ContentDocumentReader&&) noexcept = default;
    ContentDocumentReader& ContentDocumentReader::operator=(ContentDocumentReader&&) noexcept = default;
    ContentDocumentReader::~ContentDocumentReader() = default;

    IDeserializer& ContentDocumentReader::Reader() {
        if (_state->xmlReader) {
            return *_state->xmlReader;
        }
        return *_state->binaryReader;
    }

    void ContentDocumentReader::Finish(Vector<String>& findings) {
        IDeserializer& reader = Reader();
        if (_state->xmlReader) {
            for (; _state->enteredScopes > 0; --_state->enteredScopes) {
                reader.EndObject();
            }
            reader.FinishLoad();
        }
        Vector<String> found;
        AppendFindings(reader, found);
        for (String& finding : found) {
            if (eastl::find(findings.begin(), findings.end(), finding) == findings.end()) {
                findings.push_back(eastl::move(finding));
            }
        }
    }

    namespace {

        constexpr StringView kRootElement = "asset";
        constexpr AssetPurpose kParts[] = {AssetPurpose::Sim, AssetPurpose::Visual, AssetPurpose::Editor};
        constexpr pugi::xml_encoding kEncoding = pugi::encoding_utf8;

        /// A line of 0 is printed as 1: a fault of the whole text is at its start
        String Describe(StringView typeName, StringView name, int32_t line, StringView path, StringView message) {
            const int32_t shown = line > 0 ? line : 1;
            if (path.empty()) {
                return Format("{} '{}', line {}: {}", typeName, name, shown, message);
            }
            return Format("{} '{}', line {}: {}: {}", typeName, name, shown, path, message);
        }

        std::unexpected<String> Refuse(const ContentRootFolder& folder, StringView name, int32_t line, StringView message) {
            return std::unexpected(Describe(folder.cooker.rootType, name, line, {}, message));
        }

        /// What two forms of one document share: its type folder and its name
        String DocumentKey(StringView typeFolder, StringView name) {
            return Format("{}/{}", typeFolder, name);
        }

        /// What one layer holds of one document
        struct LayerFiles {
            Path xml;
            Path binary;
            size_t typeIndex = 0;
            String name;
        };

        struct Candidate {
            ContentRootDocument document;
            bool conflicted = false;
        };

        bool IsDirectory(const Path& path) {
            const Optional<FileInfo> info = GetFileInfo(path);
            return info.has_value() && info->kind == FileKind::Directory;
        }

        /// One layer of the listing: classifies its files, reports the refused ones and adds the documents to @p resolved (the upper layer replaces the lower)
        void ListLayer(const ContentRoot& root, size_t layerIndex, const Path& layer, HashMap<String, Candidate>& resolved, ContentRootListing& listing) {
            const Path folder = layer / root.folder;
            if (!IsDirectory(folder)) {
                return;
            }
            String listError;
            const Vector<ContentRootFile> files = ListContentRootFiles(root, folder, listError);
            if (!listError.empty()) {
                listing.errors.push_back(eastl::move(listError));
                return;
            }

            HashMap<String, LayerFiles> inLayer;
            Vector<String> order;
            for (const ContentRootFile& file : files) {
                const Path& relative = file.relative;
                const ContentPathClass& kind = file.kind;
                if (kind.kind == ContentPathKind::Misplaced) {
                    listing.errors.push_back(Format("{}: {}", (folder / relative).View(), kind.reason));
                    continue;
                }
                if (kind.kind == ContentPathKind::Other) {
                    continue;
                }
                const String key = DocumentKey(root.types[kind.typeIndex].folder, kind.name);
                auto [slot, isNew] = inLayer.try_emplace(key);
                if (isNew) {
                    order.push_back(key);
                    slot->second.typeIndex = kind.typeIndex;
                    slot->second.name = kind.name;
                }
                (kind.kind == ContentPathKind::Xml ? slot->second.xml : slot->second.binary) = relative;
            }

            for (const String& key : order) {
                const LayerFiles& held = inLayer.find(key)->second;
                const bool conflicted = !held.xml.Empty() && !held.binary.Empty();
                if (conflicted) {
                    listing.errors.push_back(Format("{}: a source document and a cooked one of the name '{}' are in one layer; keep one", (folder / held.xml).View(), held.name));
                }
                const bool binary = !held.binary.Empty();
                const Path& relative = binary ? held.binary : held.xml;
                Candidate& candidate = resolved[key];
                candidate.conflicted = candidate.conflicted || conflicted;
                candidate.document = {Format("{}/{}/{}", root.mount, root.folder, relative.View()), folder / relative, layerIndex, held.typeIndex, held.name, binary};
            }
        }

    }  // namespace

    std::expected<ContentDocumentReader, String> OpenContentXml(const ContentRoot& root, const ContentRootFolder& folder, StringView name, StringView text) {
        if (text.size() > ReaderLimits::kMaxXmlDocumentBytes) {
            return Refuse(folder, name, 0, "the document is larger than the limit of the XML reader");
        }
        auto state = MakeUnique<ContentDocumentReader::State>();
        state->lines.Assign(text);
        // Keeps the text outside the root element, which the strict reader refuses around the root
        const pugi::xml_parse_result parsed = LoadXmlKeepingOuterText(state->xml, text.data(), text.size(), kEncoding);
        if (!parsed) {
            return Refuse(folder, name, state->lines.LineAt(parsed.offset), Format("not XML: {}", parsed.description()));
        }
        // The engine reads any root element; the name of the root is the format's
        const pugi::xml_node asset = state->xml.document_element();
        if (StringView(asset.name()) != kRootElement) {
            return Refuse(folder, name, state->lines.LineOf(asset), Format("the root element is <{}>, expected <{}>", asset.name(), kRootElement));
        }

        state->xmlReader = MakeUnique<XmlDeserializer>();
        XmlDeserializer& reader = *state->xmlReader;
        reader.SetPurposeFilter(root.part);
        reader.SetStrictLayout(true);
        reader.SetStrictValues(true);
        reader.SetDiagnostics(DiagnosticsMode::Error);
        if (reader.LoadFromXmlNode(XmlNode(asset), &state->lines)) {
            // The parts that are not read are known, not unknown. HasKey and not NoteKnownKey: asking is what makes a name single, so a second one is a finding
            for (const AssetPurpose part : kParts) {
                if (part != root.part) {
                    static_cast<void>(reader.HasKey(PartName(part)));
                }
            }
            // The engine reports no error for a missing element: BeginObject only says false
            if (!reader.BeginObject(PartName(root.part))) {
                reader.ReportError({}, Format("there is no <{}> part", PartName(root.part)));
            } else if (!reader.BeginObject(folder.cooker.rootType)) {
                reader.ReportError({}, Format("expected one <{}> in the <{}> part", folder.cooker.rootType, PartName(root.part)));
                reader.EndObject();
            } else {
                state->enteredScopes = 2;
            }
        }
        if (reader.HasErrors() || state->enteredScopes == 0) {
            const Vector<DeserializeError>& errors = reader.GetErrors();
            if (errors.empty()) {
                return Refuse(folder, name, 0, "the document cannot be read");
            }
            return std::unexpected(Describe(folder.cooker.rootType, name, errors.front().line, errors.front().path, errors.front().errorMessage));
        }
        return ContentDocumentReader(eastl::move(state));
    }

    std::expected<ContentDocumentReader, String> OpenContentBinary(const Path& path, const ContentRootFolder& folder) {
        auto state = MakeUnique<ContentDocumentReader::State>();
        auto content = LoadContentFile(path);
        if (!content) {
            return std::unexpected(eastl::move(content.error()));
        }
        state->content = eastl::move(*content);
        state->binaryReader = MakeUnique<BinaryDeserializer>();
        if (!state->binaryReader->LoadFromContent(state->content)) {
            const Vector<DeserializeError>& errors = state->binaryReader->GetErrors();
            return std::unexpected(errors.empty() ? String("the file is not a binary document") : errors.front().errorMessage);
        }
        // After the adoption, as ConfigManager does: the stamp is in the entries
        const auto stamp = CheckContentStamp(*state->binaryReader, path.View());
        if (!stamp) {
            return std::unexpected(stamp.error());
        }
        if (stamp->rootType != folder.cooker.rootType) {
            return std::unexpected(Format("{}: the file holds a {}, the folder '{}' holds {}; cook the content again", path.View(), stamp->rootType, folder.folder, folder.cooker.rootType));
        }
        return ContentDocumentReader(eastl::move(state));
    }

    ContentRootListing ListContentRootDocuments(const FileSystem& fileSystem, const ContentRoot& root) {
        ContentRootListing listing;
        const Vector<Path> layers = fileSystem.GetMountLayers(PoolString::Intern(root.mount));
        HashMap<String, Candidate> resolved;
        for (size_t layer = 0; layer < layers.size(); ++layer) {
            ListLayer(root, layer, layers[layer], resolved, listing);
        }
        // A name in conflict in any layer is absent, not resolved to another layer's file
        for (auto& [key, candidate] : resolved) {
            if (!candidate.conflicted) {
                listing.documents.push_back(eastl::move(candidate.document));
            }
        }
        eastl::sort(listing.documents.begin(), listing.documents.end(), [&root](const ContentRootDocument& a, const ContentRootDocument& b) {
            return PathCompare(DocumentKey(root.types[a.typeIndex].folder, a.name), DocumentKey(root.types[b.typeIndex].folder, b.name)) < 0;
        });
        return listing;
    }

    std::expected<ContentDocumentReader, String> OpenContentRootDocument(const ContentRoot& root, const ContentRootDocument& document) {
        const ContentRootFolder& folder = root.types[document.typeIndex];
        if (document.binary) {
            return OpenContentBinary(document.realPath, folder);
        }
        const std::expected<Vector<uint8_t>, String> bytes = ReadFileBytes(document.realPath.View(), ReaderLimits::kMaxXmlDocumentBytes);
        if (!bytes) {
            return std::unexpected(bytes.error());
        }
        return OpenContentXml(root, folder, document.name, StringView(reinterpret_cast<const char*>(bytes->data()), bytes->size()));
    }

}  // namespace BECore
