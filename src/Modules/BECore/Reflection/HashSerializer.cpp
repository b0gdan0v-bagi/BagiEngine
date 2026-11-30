#include "HashSerializer.h"

#include <BECore/Reflection/TypeRegistry.h>
#include <EASTL/algorithm.h>

namespace BECore {

    namespace {

        /// @p walked ends the walk of a type that holds itself
        bool HoldsObjectPointer(const TypeDesc& desc, Vector<uint64_t>& walked) {
            if (desc.kind == TypeKind::Pointer) {
                return true;
            }
            if ((desc.element != nullptr && HoldsObjectPointer(*desc.element, walked)) || (desc.key != nullptr && HoldsObjectPointer(*desc.key, walked))) {
                return true;
            }
            for (const TypeDesc* alternative : desc.alternatives) {
                if (HoldsObjectPointer(*alternative, walked)) {
                    return true;
                }
            }
            if (desc.kind != TypeKind::Object || eastl::find(walked.begin(), walked.end(), desc.ObjectHash()) != walked.end()) {
                return false;
            }
            walked.push_back(desc.ObjectHash());
            const TypeRegistry& registry = TypeRegistry::GetInstance();
            if (const TypeInfo* info = registry.Find(desc.ObjectHash())) {
                for (const FieldRef& field : registry.AllFields(*info)) {
                    if (HoldsObjectPointer(*field.field->type, walked)) {
                        return true;
                    }
                }
            }
            return false;
        }

    }  // namespace

    bool HoldsObjectPointer(const TypeDesc& desc) {
        Vector<uint64_t> walked;
        return HoldsObjectPointer(desc, walked);
    }

    template <typename T>
    void HashSerializer::AddValue(HashedCall call, StringView name, T value) {
        AddCall(call, name);
        AddBytes(&value, sizeof(value));
    }

    void HashSerializer::Write(StringView name, bool value) {
        AddValue(HashedCall::Element, name, value);
    }

    void HashSerializer::Write(StringView name, int8_t value) {
        AddValue(HashedCall::Element, name, value);
    }

    void HashSerializer::Write(StringView name, uint8_t value) {
        AddValue(HashedCall::Element, name, value);
    }

    void HashSerializer::Write(StringView name, int16_t value) {
        AddValue(HashedCall::Element, name, value);
    }

    void HashSerializer::Write(StringView name, uint16_t value) {
        AddValue(HashedCall::Element, name, value);
    }

    void HashSerializer::Write(StringView name, int32_t value) {
        AddValue(HashedCall::Element, name, value);
    }

    void HashSerializer::Write(StringView name, uint32_t value) {
        AddValue(HashedCall::Element, name, value);
    }

    void HashSerializer::Write(StringView name, int64_t value) {
        AddValue(HashedCall::Element, name, value);
    }

    void HashSerializer::Write(StringView name, uint64_t value) {
        AddValue(HashedCall::Element, name, value);
    }

    void HashSerializer::Write(StringView name, float value) {
        AddValue(HashedCall::Element, name, value);
    }

    void HashSerializer::Write(StringView name, double value) {
        AddValue(HashedCall::Element, name, value);
    }

    void HashSerializer::Write(StringView name, StringView value) {
        AddText(HashedCall::Element, name, value);
    }

    void HashSerializer::Write(StringView name, const PoolString& value) {
        AddText(HashedCall::Element, name, value.ToStringView());
    }

    void HashSerializer::WriteAttribute(StringView name, bool value) {
        AddValue(HashedCall::Attribute, name, value);
    }

    void HashSerializer::WriteAttribute(StringView name, int8_t value) {
        AddValue(HashedCall::Attribute, name, value);
    }

    void HashSerializer::WriteAttribute(StringView name, uint8_t value) {
        AddValue(HashedCall::Attribute, name, value);
    }

    void HashSerializer::WriteAttribute(StringView name, int16_t value) {
        AddValue(HashedCall::Attribute, name, value);
    }

    void HashSerializer::WriteAttribute(StringView name, uint16_t value) {
        AddValue(HashedCall::Attribute, name, value);
    }

    void HashSerializer::WriteAttribute(StringView name, int32_t value) {
        AddValue(HashedCall::Attribute, name, value);
    }

    void HashSerializer::WriteAttribute(StringView name, uint32_t value) {
        AddValue(HashedCall::Attribute, name, value);
    }

    void HashSerializer::WriteAttribute(StringView name, int64_t value) {
        AddValue(HashedCall::Attribute, name, value);
    }

    void HashSerializer::WriteAttribute(StringView name, uint64_t value) {
        AddValue(HashedCall::Attribute, name, value);
    }

    void HashSerializer::WriteAttribute(StringView name, float value) {
        AddValue(HashedCall::Attribute, name, value);
    }

    void HashSerializer::WriteAttribute(StringView name, double value) {
        AddValue(HashedCall::Attribute, name, value);
    }

    void HashSerializer::WriteAttribute(StringView name, StringView value) {
        AddText(HashedCall::Attribute, name, value);
    }

    void HashSerializer::WriteAttribute(StringView name, const PoolString& value) {
        AddText(HashedCall::Attribute, name, value.ToStringView());
    }

    bool HashSerializer::BeginObject(StringView name) {
        AddCall(HashedCall::Object, name);
        return true;
    }

    void HashSerializer::EndObject() {
        AddCall(HashedCall::End, {});
    }

    bool HashSerializer::BeginArray(StringView name, StringView /*elementName*/, size_t& /*count*/) {
        AddCall(HashedCall::Array, name);
        return true;
    }

    void HashSerializer::EndArray() {
        AddCall(HashedCall::End, {});
    }

    bool HashSerializer::BeginArrayElement() {
        AddCall(HashedCall::ArrayElement, {});
        return true;
    }

    void HashSerializer::EndArrayElement() {
        AddCall(HashedCall::End, {});
    }

    void HashSerializer::AddBytes(const void* data, size_t size) {
        const auto* bytes = static_cast<const uint8_t*>(data);
        for (size_t i = 0; i < size; ++i) {
            _hash ^= bytes[i];
            _hash *= StringUtils::hashPrime;
        }
    }

    void HashSerializer::AddString(StringView text) {
        const size_t size = text.size();
        AddBytes(&size, sizeof(size));
        AddBytes(text.data(), size);
    }

    void HashSerializer::AddCall(HashedCall call, StringView name) {
        AddBytes(&call, sizeof(call));
        AddString(name);
    }

    void HashSerializer::AddText(HashedCall call, StringView name, StringView value) {
        AddCall(call, name);
        AddString(value);
    }

}  // namespace BECore
