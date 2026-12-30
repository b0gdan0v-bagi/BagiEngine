#pragma once

#include <BECore/Control/ControlProperty.h>
#include <BECore/Control/JsonTape.h>
#include <BECore/Control/JsonView.h>
#include <BECore/Control/JsonWriter.h>
#include <BECore/Widgets/ContentCheck.h>
#include <BECore/Widgets/ContentDocuments.h>
#include <BECore/Widgets/ContentFindings.h>
#include <BECore/Widgets/XmlFileDocument.h>
#include <gtest/gtest.h>

/// What a test asks a content document: a refusal comes back as its code, so that one EXPECT_EQ holds either outcome
namespace BECore::Tests {

    inline ContentAddress At(StringView path, StringView component = {}, StringView node = {}) {
        ContentAddress address;
        address.path = String(path);
        if (!component.empty()) {
            address.component = String(component);
        }
        if (!node.empty()) {
            address.node = SceneNodeRef{String(node), 0};
        }
        return address;
    }

    inline PropertyValue Number(int64_t value) {
        return PropertyValue(std::in_place_type<int64_t>, value);
    }

    inline PropertyValue Text(StringView value) {
        return PropertyValue(std::in_place_type<String>, String(value));
    }

    /// The value as JSON, or the code of the refusal
    inline String Read(ContentDocument& document, const ContentAddress& address) {
        const std::expected<PropertyValue, ControlError> value = document.Get(address);
        if (!value) {
            return String(value.error().code);
        }
        String text;
        JsonWriter writer(text);
        WritePropertyValue(writer, *value);
        return text;
    }

    inline String Read(ContentDocument& document, StringView path) {
        return Read(document, At(path));
    }

    /// Empty, or the code of the refusal
    inline String Write(ContentDocument& document, const ContentAddress& address, const PropertyValue& value) {
        const std::expected<void, ControlError> written = document.Set(address, value);
        return written ? String() : String(written.error().code);
    }

    inline String Write(ContentDocument& document, StringView path, const PropertyValue& value) {
        return Write(document, At(path), value);
    }

    /// The snapshot, or the code of the refusal
    inline String Snapshot(ContentDocument& document, const ContentAddress& address) {
        String text;
        JsonWriter writer(text);
        const std::expected<void, ControlError> written = document.WriteSnapshot(address, writer);
        return written ? text : String(written.error().code);
    }

    inline String Snapshot(ContentDocument& document, StringView path = {}) {
        return Snapshot(document, At(path));
    }

    /// `changed` or `same` for a put that was taken, or the code of the refusal
    inline String Put(ContentDocument& document, const ContentAddress& address, StringView json) {
        JsonTape tape;
        EXPECT_TRUE(tape.Parse(json).has_value()) << String(json).c_str();
        const std::expected<bool, ControlError> changed = document.Put(address, JsonView(tape, 0));
        return changed ? String(*changed ? "changed" : "same") : String(changed.error().code);
    }

    inline String Put(ContentDocument& document, StringView path, StringView json) {
        return Put(document, At(path), json);
    }

    /// `<at> of <size>` of an insert that was taken, or the code of the refusal; @p json is the `value` when it is not empty
    inline String Insert(ContentDocument& document, const ContentAddress& address, Optional<size_t> at, StringView type = {}, StringView json = {}) {
        JsonTape tape;
        Optional<JsonView> element;
        if (!json.empty()) {
            EXPECT_TRUE(tape.Parse(json).has_value()) << String(json).c_str();
            element = JsonView(tape, 0);
        }
        const std::expected<ListEditResult, ControlError> inserted = document.ListInsert(address, at, type, element);
        return inserted ? Format("{} of {}", inserted->at, inserted->size) : String(inserted.error().code);
    }

    inline String Insert(ContentDocument& document, StringView path, Optional<size_t> at, StringView type = {}, StringView json = {}) {
        return Insert(document, At(path), at, type, json);
    }

    /// Insert() for a list whose elements have one type, which the call does not name
    inline String InsertValue(ContentDocument& document, const ContentAddress& address, Optional<size_t> at, StringView json = {}) {
        return Insert(document, address, at, {}, json);
    }

    inline String InsertValue(ContentDocument& document, StringView path, Optional<size_t> at, StringView json = {}) {
        return Insert(document, At(path), at, {}, json);
    }

    inline String Remove(ContentDocument& document, const ContentAddress& address, size_t at) {
        const std::expected<ListEditResult, ControlError> removed = document.ListRemove(address, at);
        return removed ? Format("{} of {}", removed->at, removed->size) : String(removed.error().code);
    }

    inline String Remove(ContentDocument& document, StringView path, size_t at) {
        return Remove(document, At(path), at);
    }

    /// The notes of a save that has to succeed
    inline Vector<String> Save(ContentDocument& document) {
        std::expected<Vector<String>, ControlError> saved = document.Save();
        if (!saved) {
            ADD_FAILURE() << saved.error().message.c_str();
            return {};
        }
        return std::move(*saved);
    }

    /// `saved`, or the code and the message of the refusal
    inline String SaveError(ContentDocument& document) {
        const std::expected<Vector<String>, ControlError> saved = document.Save();
        return saved ? String("saved") : Format("{}: {}", saved.error().code, saved.error().message);
    }

    inline Optional<EditResult> Undo(XmlFileDocument& document) {
        const auto result = document.Undo();
        return result ? Optional<EditResult>(*result) : Optional<EditResult>();
    }

    inline Optional<EditResult> Redo(XmlFileDocument& document) {
        const auto result = document.Redo();
        return result ? Optional<EditResult>(*result) : Optional<EditResult>();
    }

    inline Optional<EditResult> Jump(ContentDocument& document, size_t position) {
        const auto result = document.JumpTo(position);
        return result ? Optional<EditResult>(*result) : Optional<EditResult>();
    }

    /// The messages of `content_validate` for the document as it is, a line each
    inline String Findings(ContentDocument& document) {
        ContentFindings findings;
        ContentCheckSources sources;
        EXPECT_TRUE(document.Validate(sources, findings).has_value());
        String all;
        for (const ContentFinding& finding : findings.GetKept()) {
            all += finding.message;
            all += '\n';
        }
        return all;
    }

    /// The calls above over the one document of a case, under the names without the document
    class ContentDocumentFixture : public ::testing::Test {
    protected:
        virtual XmlFileDocument& Document() = 0;

        String Read(const ContentAddress& address) {
            return Tests::Read(Document(), address);
        }

        String Read(StringView path) {
            return Tests::Read(Document(), path);
        }

        String Write(StringView path, const PropertyValue& value) {
            return Tests::Write(Document(), path, value);
        }

        String Snapshot(const ContentAddress& address) {
            return Tests::Snapshot(Document(), address);
        }

        String Snapshot(StringView path = {}) {
            return Tests::Snapshot(Document(), path);
        }

        String Put(const ContentAddress& address, StringView json) {
            return Tests::Put(Document(), address, json);
        }

        String Put(StringView path, StringView json) {
            return Tests::Put(Document(), path, json);
        }

        String Insert(const ContentAddress& address, Optional<size_t> at, StringView type = {}, StringView json = {}) {
            return Tests::Insert(Document(), address, at, type, json);
        }

        String Insert(StringView path, Optional<size_t> at, StringView type = {}, StringView json = {}) {
            return Tests::Insert(Document(), path, at, type, json);
        }

        String InsertValue(StringView path, Optional<size_t> at, StringView json = {}) {
            return Tests::InsertValue(Document(), path, at, json);
        }

        String Remove(const ContentAddress& address, size_t at) {
            return Tests::Remove(Document(), address, at);
        }

        String Remove(StringView path, size_t at) {
            return Tests::Remove(Document(), path, at);
        }

        Vector<String> Save() {
            return Tests::Save(Document());
        }

        String SaveError() {
            return Tests::SaveError(Document());
        }

        Optional<EditResult> Undo() {
            return Tests::Undo(Document());
        }

        Optional<EditResult> Redo() {
            return Tests::Redo(Document());
        }

        Optional<EditResult> Jump(size_t position) {
            return Tests::Jump(Document(), position);
        }
    };

}  // namespace BECore::Tests
