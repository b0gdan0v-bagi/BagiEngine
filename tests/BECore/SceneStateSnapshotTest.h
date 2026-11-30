#pragma once

#include <BECore/Scene/IComponent.h>
#include <cstdint>

namespace BECore::Tests {

    /// Counts its living objects and the updates they hear by a plain Subscribe, which no removal from a scene ends: only the death of the object does
    class PlainListenerComponent : public IComponent {
        BE_CLASS(PlainListenerComponent)
    public:
        PlainListenerComponent() {
            ++alive;
        }
        ~PlainListenerComponent() override {
            --alive;
        }

        static inline int32_t alive = 0;
        static inline int32_t heard = 0;

        void OnAttached() override;

    private:
        void OnUpdate() {
            ++heard;
        }
    };

    /// Makes a generated node when it is attached and puts it ahead of every node under the root
    class FrontNodeTestComponent : public IComponent {
        BE_CLASS(FrontNodeTestComponent)
    public:
        FrontNodeTestComponent() = default;
        ~FrontNodeTestComponent() override = default;

        void OnAttached() override;
    };

}  // namespace BECore::Tests
