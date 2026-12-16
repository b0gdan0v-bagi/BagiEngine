#include "XmlShape.h"

namespace BECore {

    namespace {

        template <typename T>
        Optional<size_t> FindByName(const Vector<T>& items, StringView name) {
            for (size_t i = 0; i < items.size(); ++i) {
                if (items[i].name == name) {
                    return i;
                }
            }
            return std::nullopt;
        }

    }  // namespace

    Optional<size_t> XmlShape::FindAttribute(StringView name) const {
        return FindByName(attributes, name);
    }

    Optional<size_t> XmlShape::FindList(StringView name) const {
        return FindByName(lists, name);
    }

    XmlShapeRegistry& XmlShapeRegistry::GetInstance() {
        static XmlShapeRegistry instance;
        return instance;
    }

    void XmlShapeRegistry::Register(XmlShapedConfigEntry entry) {
        const bool named = entry.stem.empty() != entry.projectFile.empty() && entry.shape != nullptr && !entry.rootElement.empty();
        ASSERT(named, "a shaped config names a stem or a project file, a root element and a shape");
        const bool taken = (!entry.stem.empty() && FindByStem(entry.stem) != nullptr) || (!entry.projectFile.empty() && FindByFile(entry.projectFile) != nullptr);
        ASSERT(!taken, "a file has one shape");
        if (!named || taken) {
            return;
        }
        _entries.push_back(MakeUnique<XmlShapedConfigEntry>(eastl::move(entry)));
    }

    const XmlShapedConfigEntry* XmlShapeRegistry::FindByStem(StringView stem) const {
        for (const UniquePtr<XmlShapedConfigEntry>& entry : _entries) {
            if (!entry->stem.empty() && entry->stem == stem) {
                return entry.get();
            }
        }
        return nullptr;
    }

    const XmlShapedConfigEntry* XmlShapeRegistry::FindByFile(StringView name) const {
        for (const UniquePtr<XmlShapedConfigEntry>& entry : _entries) {
            if (!entry->projectFile.empty() && entry->projectFile == name) {
                return entry.get();
            }
        }
        return nullptr;
    }

}  // namespace BECore
