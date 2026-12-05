#include "ReflectedEditState.h"

#include <BECore/Reflection/HashSerializer.h>
#include <BECore/Reflection/OpenDeserializer.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Reflection/XmlSerializer.h>

namespace BECore {

    namespace {

        /// What `FieldDesc::save` and `load` of @p field take: the part of @p object that declares the field
        void* FieldOwner(const TypedRef& object, const FieldRef& field) {
            return static_cast<char*>(object.object) + field.offset - field.field->offset;
        }

    }  // namespace

    uint64_t HashReflectedField(const TypedRef& object, const FieldRef& field) {
        HashSerializer hash;
        field.field->save(FieldOwner(object, field), hash);
        return hash.Hash();
    }

    String SaveReflectedField(const TypedRef& object, const FieldRef& field) {
        XmlSerializer saved;
        field.field->save(FieldOwner(object, field), saved);
        return saved.SaveToString();
    }

    const Vector<FieldRef>& ReflectedFieldLayouts::Of(const TypeInfo& type) {
        if (const auto found = _layouts.find(type.Hash()); found != _layouts.end()) {
            return *found->second;
        }
        UniquePtr<Vector<FieldRef>> layout = MakeUnique<Vector<FieldRef>>();
        for (const FieldRef& field : TypeRegistry::GetInstance().AllFields(type)) {
            if (field.field->save != nullptr && field.field->load != nullptr && (_isLeftOut == nullptr || !_isLeftOut(field))) {
                layout->push_back(field);
            }
        }
        return *_layouts.emplace(type.Hash(), eastl::move(layout)).first->second;
    }

    void ReflectedEditState::Capture(const TypedRef& object, ReflectedFieldLayouts& layouts) {
        _layout = object ? &layouts.Of(*object.type) : nullptr;
        // The slots are reused, with the texts in them: a field that saves what the slot holds keeps its text
        _fields.resize(_layout != nullptr ? _layout->size() : 0);
        for (size_t i = 0; i < _fields.size(); ++i) {
            const FieldRef& ref = (*_layout)[i];
            Field& field = _fields[i];
            const uint64_t hash = HashReflectedField(object, ref);
            if (field.desc != ref.field || field.hash != hash) {
                field = {ref.field, hash, SaveReflectedField(object, ref)};
            }
        }
    }

    Vector<ReflectedFieldChange> ReflectedEditState::Diff(const TypedRef& object) const {
        Vector<ReflectedFieldChange> changes;
        for (size_t i = 0; i < _fields.size(); ++i) {
            const FieldRef& ref = (*_layout)[i];
            const Field& captured = _fields[i];
            if (HashReflectedField(object, ref) != captured.hash) {
                changes.push_back({ref.field, captured.text, SaveReflectedField(object, ref)});
            }
        }
        return changes;
    }

    Vector<ReflectedFieldText> ReflectedEditState::Texts() const {
        Vector<ReflectedFieldText> texts;
        texts.reserve(_fields.size());
        for (const Field& field : _fields) {
            texts.push_back({field.desc, field.text});
        }
        return texts;
    }

    bool LoadReflectedField(const TypedRef& object, const FieldDesc& field, const String& text) {
        for (const FieldRef& ref : TypeRegistry::GetInstance().AllFields(*object.type)) {
            if (ref.field == &field) {
                XmlDeserializer reader;
                if (reader.LoadFromString(text)) {
                    field.load(FieldOwner(object, ref), reader);
                }
                if (reader.HasErrors()) {
                    LogDeserializeErrors("ReflectedEditState", reader);
                    return false;
                }
                return true;
            }
        }
        return false;
    }

}  // namespace BECore
