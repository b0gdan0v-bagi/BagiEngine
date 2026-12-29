#pragma once

#include <BECore/Logger/Logger.h>
#include <BECore/Utils/Singleton.h>
#include <cstdint>

namespace BECore {

    template <typename TRegistry, typename TItem>
    class SingleRegistry;

    /**
     * @brief One registration in a registry singleton, ended when the handle ends
     *
     * Move-only; a default or moved-from one is empty. It asks for the singleton each time, so it may outlive the registry
     * (a test destroys it). `TRegistry` makes its handle a friend and has a private `Unregister(uint64_t token)` that ignores a token it does not hold.
     */
    template <typename TRegistry>
    class RegistrationHandle {
    public:
        RegistrationHandle() = default;

        ~RegistrationHandle() {
            Reset();
        }

        RegistrationHandle(const RegistrationHandle&) = delete;
        RegistrationHandle& operator=(const RegistrationHandle&) = delete;

        RegistrationHandle(RegistrationHandle&& other) noexcept : _token(other._token) {
            other._token = 0;
        }

        RegistrationHandle& operator=(RegistrationHandle&& other) noexcept {
            if (this != &other) {
                Reset();
                _token = other._token;
                other._token = 0;
            }
            return *this;
        }

        /// Unregisters now; nothing for an empty handle
        void Reset() {
            if (_token != 0) {
                if (TRegistry::IsInstanceCreated()) {
                    TRegistry::GetInstance().Unregister(_token);
                }
                _token = 0;
            }
        }

        [[nodiscard]] explicit operator bool() const {
            return _token != 0;
        }

    private:
        friend TRegistry;
        template <typename TOther, typename TItem>
        friend class SingleRegistry;

        explicit RegistrationHandle(uint64_t token) : _token(token) {}

        uint64_t _token = 0;
    };

    /**
     * @brief A registry singleton that holds one item: the last registered one
     *
     * A registration replaces the one before, whose handle then unregisters nothing, and logs `TRegistry::kReplacedWarning`.
     * Main thread only, so it takes no lock.
     */
    template <typename TRegistry, typename TItem>
    class SingleRegistry : public Singleton<TRegistry> {
    public:
        /// Makes @p item the one `Get()` answers; it must outlive the handle
        [[nodiscard]] RegistrationHandle<TRegistry> Register(TItem& item) {
            if (_item != nullptr && _item != &item) {
                LOG_WARNING("{}", TRegistry::kReplacedWarning);
            }
            _item = &item;
            _token = _nextToken++;
            return RegistrationHandle<TRegistry>(_token);
        }

        /// The registered item, or null
        [[nodiscard]] TItem* Get() const {
            return _item;
        }

    protected:
        SingleRegistry() = default;

    private:
        friend class RegistrationHandle<TRegistry>;

        void Unregister(uint64_t token) {
            if (token == _token) {
                _item = nullptr;
                _token = 0;
            }
        }

        TItem* _item = nullptr;
        uint64_t _token = 0;
        uint64_t _nextToken = 1;
    };

}  // namespace BECore
