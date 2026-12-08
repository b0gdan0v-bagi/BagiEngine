#pragma once

#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Utils/MoveOnlyFunction.h>

namespace BECore::Tests {

    /// Writes in its draw what the test says, as a component of a game that sets up what it shows there. A copy and a restored one write nothing.
    /// Its own header: a test that loads the type needs its generated traits, and a `.gen.hpp` is included from one `.cpp` only.
    class DrawWriteTestComponent : public IComponent {
        BE_CLASS(DrawWriteTestComponent)
    public:
        MoveOnlyFunction<void()> onDraw;

        void OnDraw() override {
            if (onDraw) {
                onDraw();
            }
        }
    };

}  // namespace BECore::Tests
