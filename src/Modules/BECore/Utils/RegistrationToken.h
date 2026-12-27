#pragma once

#include <cstdint>
#include <utility>

namespace BECore {

    /**
     * @brief One registration in an owner: calls `(owner.*Unregister)(token)` once, when it is destroyed or reset
     *
     * Move-only; a default or moved-from one is empty. It must not outlive the owner, which it holds by a raw pointer: an owner that
     * may die first needs a handle of its own with a shared link.
     */
    template <typename TOwner, auto Unregister>
    class RegistrationToken {
    public:
        RegistrationToken() = default;
        RegistrationToken(TOwner& owner, uint64_t token) : _owner(&owner), _token(token) {}

        ~RegistrationToken() {
            Reset();
        }

        RegistrationToken(const RegistrationToken&) = delete;
        RegistrationToken& operator=(const RegistrationToken&) = delete;

        RegistrationToken(RegistrationToken&& other) noexcept : _owner(std::exchange(other._owner, nullptr)), _token(other._token) {}

        RegistrationToken& operator=(RegistrationToken&& other) noexcept {
            if (this != &other) {
                // The old registration ends last, on a local: what Unregister destroys may be what holds `other`
                const RegistrationToken old(std::move(*this));
                _owner = std::exchange(other._owner, nullptr);
                _token = other._token;
            }
            return *this;
        }

        /// Unregisters now; nothing for an empty token
        void Reset() {
            // Empty before the call: what Unregister destroys may reset this token again
            if (TOwner* owner = std::exchange(_owner, nullptr)) {
                (owner->*Unregister)(_token);
            }
        }

        [[nodiscard]] explicit operator bool() const {
            return _owner != nullptr;
        }

    private:
        TOwner* _owner = nullptr;
        uint64_t _token = 0;
    };

}  // namespace BECore
