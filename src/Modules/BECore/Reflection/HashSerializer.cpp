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

    void HashSerializer::AddBytes(const void* data, size_t size) {
        const auto* bytes = static_cast<const uint8_t*>(data);
        for (size_t i = 0; i < size; ++i) {
            _hash ^= bytes[i];
            _hash *= StringUtils::kHashPrime;
        }
    }

}  // namespace BECore
