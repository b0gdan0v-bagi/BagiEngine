#pragma once

#include <BECore/Control/ControlProperty.h>
#include <BECore/Control/JsonStreamSerializer.h>
#include <BECore/Reflection/TypedRef.h>
#include <BECore/Widgets/ContentDocuments.h>
#include <EASTL/algorithm.h>

namespace BECore::Fuzz {

    /// A content document with no file behind it: a reflected object that the caller keeps. The public members are what a caller sets up and looks at
    class MemoryDocument final : public ContentDocument {
    public:
        MemoryDocument(EditorDocumentState state, TypedRef object) : info(std::move(state)), root(object) {}

        EditorDocumentState info;
        TypedRef root;
        bool opened = false;
        Optional<ControlError> openRefusal;
        Optional<ControlError> saveRefusal;
        /// What a save moves `info.file` to, as a content overlay does; empty keeps it
        String savedFile;
        /// What a save answers
        Vector<String> saveNotes;
        /// The address of the last `Get`, `Set` or `WriteSnapshot`, whether it was taken or refused
        Optional<ContentAddress> asked;

        [[nodiscard]] EditorDocumentState GetInfo() const override {
            return info;
        }

        [[nodiscard]] std::expected<PropertyValue, ControlError> Get(const ContentAddress& address) override {
            asked = address;
            if (const auto taken = RequirePathAddress(address); !taken) {
                return std::unexpected(taken.error());
            }
            std::expected<PropertyValue, PropertyError> value = GetProperty(root, StringView(address.path));
            if (!value) {
                return std::unexpected(MakePropertyControlError(value.error()));
            }
            return std::move(*value);
        }

        [[nodiscard]] std::expected<void, ControlError> Set(const ContentAddress& address, const PropertyValue& value) override {
            asked = address;
            if (auto taken = RequirePathAddress(address); !taken) {
                return taken;
            }
            // Never authoring: the fuzz target writes through this, and its requests must not grow the pool
            if (const auto written = SetClientProperty(root, StringView(address.path), value, /*authoring=*/false); !written) {
                return std::unexpected(MakePropertyControlError(written.error()));
            }
            info.dirty = true;
            return {};
        }

        [[nodiscard]] std::expected<void, ControlError> WriteSnapshot(const ContentAddress& address, JsonWriter& writer) override {
            asked = address;
            if (auto taken = RequirePathAddress(address); !taken) {
                return taken;
            }
            if (address.path.empty()) {
                JsonStreamSerializer serializer(writer);
                root.type->serialize(root.object, serializer);
                serializer.Finish();
                return {};
            }
            const std::expected<PropertyValue, ControlError> value = Get(address);
            if (!value) {
                return std::unexpected(value.error());
            }
            WritePropertyValue(writer, *value);
            return {};
        }

        [[nodiscard]] std::expected<Vector<String>, ControlError> Save() override {
            if (saveRefusal) {
                return std::unexpected(*saveRefusal);
            }
            info.dirty = false;
            if (!savedFile.empty()) {
                info.file = savedFile;
            }
            return saveNotes;
        }
    };

    /// A source of MemoryDocument
    class MemoryDocumentSource final : public ContentDocumentSource {
    public:
        explicit MemoryDocumentSource(EditorDocumentKind kind) : _kind(kind) {}

        /// The closed document `<kind>:<name>` of the file `config/<name>.xml` over @p root
        MemoryDocument& Add(StringView name, TypedRef root) {
            EditorDocumentState info;
            info.kind = _kind;
            info.name = String(name);
            info.id = Format("{}:{}", EditorDocumentKindName(_kind).ToStringView(), name);
            info.path = Format("config/{}.xml", name);
            info.file = Format("/memory/config/{}.xml", name);
            _documents.push_back(MakeUnique<MemoryDocument>(std::move(info), root));
            return *_documents.back();
        }

        [[nodiscard]] EditorDocumentKind GetKind() const override {
            return _kind;
        }

        void AppendFiles(Vector<EditorDocumentState>& out) override {
            for (const UniquePtr<MemoryDocument>& document : _documents) {
                out.push_back(document->info);
            }
        }

        [[nodiscard]] std::expected<ContentDocument*, ControlError> Open(StringView path) override {
            for (const UniquePtr<MemoryDocument>& document : _documents) {
                if (StringView(document->info.path) != path) {
                    continue;
                }
                if (document->openRefusal) {
                    return std::unexpected(*document->openRefusal);
                }
                document->opened = true;
                return document.get();
            }
            return nullptr;
        }

        [[nodiscard]] ContentDocument* Find(StringView id) override {
            const auto found =
                eastl::find_if(_documents.begin(), _documents.end(), [id](const UniquePtr<MemoryDocument>& document) { return document->opened && StringView(document->info.id) == id; });
            return found != _documents.end() ? found->get() : nullptr;
        }

    private:
        EditorDocumentKind _kind;
        Vector<UniquePtr<MemoryDocument>> _documents;
    };

}  // namespace BECore::Fuzz
