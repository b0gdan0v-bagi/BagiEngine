#pragma once

#include <BECore/Logger/Logger.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/RegistrationToken.h>
#include <cstdint>
#include <utility>

namespace BECore {

    /**
     * @brief Named values, each held until the Handle of its registration goes
     *
     * No lock: one thread. Names are `String` and are looked up as text, never interned, so a name from data is safe. A registry may
     * have a parent: a name its own values do not hold is looked up there. It neither moves nor copies, since handles point at it, and
     * it must outlive them.
     */
    template <typename TValue>
    class NamedRegistry {
    private:
        // Declared first: Handle names it
        void Unregister(uint64_t token) {
            for (auto it = _entries.begin(); it != _entries.end(); ++it) {
                if (it->second.token == token) {
                    _entries.erase(it);
                    return;
                }
            }
        }

    public:
        /// Removes its registration when destroyed; nothing once the name was registered again
        using Handle = RegistrationToken<NamedRegistry, &NamedRegistry::Unregister>;

        /// @p label names the registry in the log
        explicit NamedRegistry(StringView label) : _label(label) {}

        NamedRegistry(const NamedRegistry&) = delete;
        NamedRegistry& operator=(const NamedRegistry&) = delete;

        /// Holds @p value under @p name; a value of the same name is replaced and a warning logged
        [[nodiscard]] Handle Register(StringView name, TValue value) {
            const uint64_t token = _nextToken++;
            const auto found = _entries.find(name);
            if (found != _entries.end()) {
                LOG_WARNING("[{}] '{}' is registered again, the new value replaces the old one", _label, name);
                // The token first: the old value's destructor may drop the old handle
                found->second.token = token;
                found->second.value = std::move(value);
            } else {
                _entries.emplace(String(name), Entry{std::move(value), token});
            }
            return Handle(*this, token);
        }

        /// The value of @p name, own before the parent's; null when unknown. Holds until the name is registered again or removed. Allocates nothing
        [[nodiscard]] TValue* Find(StringView name) const {
            const auto found = _entries.find(name);
            if (found != _entries.end()) {
                return &found->second.value;
            }
            return _parent != nullptr ? _parent->Find(name) : nullptr;
        }

        [[nodiscard]] bool Contains(StringView name) const {
            return Find(name) != nullptr;
        }

        /// Not owned, it must outlive this one. The registry itself is refused and logged; a longer cycle is the caller's bug
        void SetParent(const NamedRegistry* parent) {
            if (parent == this) {
                LOG_ERROR("[{}] a registry cannot be its own parent, the parent is not set", _label);
                return;
            }
            _parent = parent;
        }

    private:
        struct Entry {
            TValue value;
            uint64_t token = 0;
        };

        String _label;
        /// Mutable: the constness of a registry is about which names it has, not about the values it gives out
        mutable Map<String, Entry> _entries;
        uint64_t _nextToken = 1;
        const NamedRegistry* _parent = nullptr;
    };

}  // namespace BECore
