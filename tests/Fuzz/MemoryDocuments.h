#pragma once

#include <BECore/Control/ControlProperty.h>
#include <BECore/Control/JsonStreamSerializer.h>
#include <BECore/Edit/CommandHistory.h>
#include <BECore/Reflection/TypedRef.h>
#include <BECore/Widgets/ContentDocuments.h>
#include <EASTL/algorithm.h>

namespace BECore::Fuzz {

    /// A write of a leaf of a MemoryDocument that changed it: both values, by the path
    class MemoryEdit final : public IEditCommand {
    public:
        MemoryEdit(String path, PropertyValue before, PropertyValue after) : path(std::move(path)), before(std::move(before)), after(std::move(after)) {}

        String path;
        PropertyValue before;
        PropertyValue after;
    };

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
        /// The steps of the writes that changed a value; a kind with none leaves `keepsHistory` false
        CommandHistory history;
        bool keepsHistory = true;
        /// Whether a step is applied again, or dropped as one that no longer fits
        bool refuseSteps = false;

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
            const std::expected<PropertyValue, PropertyError> before = GetProperty(root, StringView(address.path));
            // Never authoring: the fuzz target writes through this, and its requests must not grow the pool
            if (const auto written = SetClientProperty(root, StringView(address.path), value, /*authoring=*/false); !written) {
                return std::unexpected(MakePropertyControlError(written.error()));
            }
            info.dirty = true;
            const std::expected<PropertyValue, PropertyError> after = GetProperty(root, StringView(address.path));
            if (keepsHistory && before && after && *before != *after) {
                EditStep step;
                step.label = address.path;
                step.commands.push_back(MakeUnique<MemoryEdit>(address.path, *before, *after));
                history.Push(std::move(step));
            }
            return {};
        }

        [[nodiscard]] std::expected<CommandHistory*, ControlError> GetHistory() override {
            return keepsHistory ? &history : nullptr;
        }

        [[nodiscard]] std::expected<EditResult, ControlError> JumpTo(size_t position) override {
            const EditResult result = history.JumpTo(position, [this](IEditCommand& command, EditSide side) {
                const auto& edit = static_cast<MemoryEdit&>(command);
                return !refuseSteps && SetClientProperty(root, StringView(edit.path), side == EditSide::Before ? edit.before : edit.after, /*authoring=*/false).has_value();
            });
            info.dirty = !history.IsAtSavedPoint();
            return result;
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
            history.MarkSaved();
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
