#include "ChangeToRandomColorDebugComponent.h"

#include <BECore/Dump/RngState.h>
#include <BECore/Random/Rng.h>
#include <BECore/Scene/Components/QuadRendererComponent.h>
#include <BECore/Scene/SceneNode.h>
#include <Events/InputEvents.h>
#include <Generated/ChangeToRandomColorDebugComponent.gen.hpp>

namespace BECore {

    namespace {

        // Fixed: a debug colour needs no determinism, but a replay of a recorded session then recolours the same way
        constexpr uint64_t kColorSeed = 0xC0105;
        constexpr uint8_t kMaxChannel = 255;
        constexpr StringView kRngName = "rng";

    }  // namespace

    void ChangeToRandomColorDebugComponent::OnAttached() {
        _rng = Rng(kColorSeed);
        SubscribeInScene<InputEvents::ActionEvent, &ChangeToRandomColorDebugComponent::OnAction>(this);
    }

    void ChangeToRandomColorDebugComponent::SaveRunState(ISerializer& serializer, RunStateNotes& /*notes*/) {
        WriteRng(serializer, kRngName, _rng);
    }

    bool ChangeToRandomColorDebugComponent::ReadRunState(IDeserializer& deserializer) {
        return ReadRng(deserializer, kRngName, _rng);
    }

    void ChangeToRandomColorDebugComponent::ApplyRunState(const IComponent& dumped) {
        _rng = static_cast<const ChangeToRandomColorDebugComponent&>(dumped)._rng;
    }

    void ChangeToRandomColorDebugComponent::OnAction(const InputEvents::ActionEvent& e) {
        if (!_actionFilter.Empty() && e.action != _actionFilter) {
            return;
        }

        auto quad = GetNode().GetComponent<QuadRendererComponent>();
        if (!quad) {
            return;
        }

        const uint8_t r = _rng.UniformInt<uint8_t>(0, kMaxChannel);
        const uint8_t g = _rng.UniformInt<uint8_t>(0, kMaxChannel);
        const uint8_t b = _rng.UniformInt<uint8_t>(0, kMaxChannel);
        quad->_color = Color{r, g, b, kMaxChannel};
    }

}  // namespace BECore
