#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Renderer/Material/MaterialResource.h>
#include <BECore/Renderer/Render3D/Scene3D.h>
#include <BECore/Resource/ResourceHandle.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <Widgets/AssetInspector/ModelPreview.h>
#include <cstdint>

namespace BECore {

    class IRenderTarget;
    class IRenderer;

    /// What a MaterialPreview shows its material on: a shape made for it, or with `Model` a model a person picks
    CORE_ENUM(MaterialPreviewShape, uint8_t, Sphere, Cube, Quad, Model)

    /**
     * @brief The material of a `.material.xml` file on a shape, drawn by a ModelPreview
     *
     * Each Render() draws the resource of the file as it is then, so what is written into it shows with nothing to call. A picked model stands in
     * its rest pose. The GPU objects are the ModelPreview's, so its rule of when they may be let go holds for SetShape(), SetModelPath() and the
     * destructor.
     */
    class MaterialPreview {
    public:
        static constexpr StringView kNoMaterial = "The material could not be loaded; the log says why";
        static constexpr StringView kNoModel = "Pick a model to show the material on";

        /// Opens with the sphere
        explicit MaterialPreview(PoolString path);

        /// Another shape is seen as it opens: the sphere and the cube from a little aside and above, the quad and a model head on
        void SetShape(MaterialPreviewShape shape);
        [[nodiscard]] MaterialPreviewShape GetShape() const {
            return _shape;
        }

        /// The model of the shape `Model`, empty for none; kept while another shape shows
        void SetModelPath(PoolString path);
        [[nodiscard]] PoolString GetModelPath() const {
            return _modelPath;
        }

        /// Orbits the camera, as ModelPreview::Turn()
        void Turn(float yaw, float pitch) {
            _view.Turn(yaw, pitch);
        }

        /**
         * @brief Draws the shape into the preview's target, lit by @p lights without their shadow. A warmed call allocates nothing
         * @return the target, or null with the reason in `GetProblem`
         */
        const IRenderTarget* Render(IRenderer& renderer, const Lights3D& lights);

        /// Gives the target back, in a frame that has not named it
        void ReleaseTarget() {
            _view.ReleaseTarget();
        }

        /// Why the last `Render` gave no picture; empty when it gave one
        [[nodiscard]] StringView GetProblem() const {
            return _problem;
        }

    private:
        /// Hands the view what `_shape` and `_modelPath` name
        void ShowShape();

        ResourceHandle<MaterialResource> _material;
        ModelPreview _view;
        PoolString _modelPath;
        StringView _problem;  // a literal or the view's
        MaterialPreviewShape _shape = MaterialPreviewShape::Sphere;
    };

}  // namespace BECore
