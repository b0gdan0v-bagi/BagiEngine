#pragma once

#include <BECore/Renderer/ViewTransform.h>
#include <BECore/Scene/IComponent.h>

namespace BECore::Tests {

    /// Records the renderer's view transform as a component that draws itself finds it
    class Camera2DProbe : public IComponent {
        BE_CLASS(Camera2DProbe)
    public:
        Camera2DProbe() = default;
        ~Camera2DProbe() override = default;

        ViewTransform seen;

        void OnDraw() override;
    };

}  // namespace BECore::Tests
