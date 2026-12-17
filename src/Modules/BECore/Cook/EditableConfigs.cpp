#include "EditableConfigs.h"

namespace BECore {

    EditableConfigRegistry& EditableConfigRegistry::GetInstance() {
        static EditableConfigRegistry instance;
        return instance;
    }

    void EditableConfigRegistry::Register(EditableConfigEntry entry) {
        const bool named = !entry.stem.empty() || !entry.rootElement.empty();
        ASSERT(named, "an editable config names a stem or a root element");
        const bool taken = (!entry.stem.empty() && FindByStem(entry.stem) != nullptr) || (!entry.rootElement.empty() && FindByRootElement(entry.rootElement) != nullptr);
        ASSERT(!taken, "a stem and a root element have one editable config");
        if (!named || taken) {
            return;
        }
        _entries.push_back(eastl::move(entry));
    }

    void EditableConfigRegistry::RegisterCheck(StringView rootType, ConfigCheckFunction check) {
        const bool taken = FindCheck(rootType) != nullptr;
        ASSERT(!taken, "a document type has one check");
        if (taken) {
            return;
        }
        _checks.push_back({rootType, eastl::move(check)});
    }

    const EditableConfigEntry* EditableConfigRegistry::FindByStem(StringView stem) const {
        for (const EditableConfigEntry& entry : _entries) {
            if (!entry.stem.empty() && entry.stem == stem) {
                return &entry;
            }
        }
        return nullptr;
    }

    const EditableConfigEntry* EditableConfigRegistry::FindByRootElement(StringView rootElement) const {
        for (const EditableConfigEntry& entry : _entries) {
            if (!entry.rootElement.empty() && entry.rootElement == rootElement) {
                return &entry;
            }
        }
        return nullptr;
    }

    const ConfigCheckFunction* EditableConfigRegistry::FindCheck(StringView rootType) const {
        for (const ConfigCheckEntry& entry : _checks) {
            if (entry.rootType == rootType) {
                return &entry.check;
            }
        }
        return nullptr;
    }

    StringView EditableConfigRegistry::ListElementName(const EditableConfigEntry& entry, StringView field) {
        for (const EditableListElement& list : entry.listElements) {
            if (list.field == field) {
                return list.element;
            }
        }
        return {};
    }

}  // namespace BECore
