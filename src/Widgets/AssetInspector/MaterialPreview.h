#pragma once

#include <BECore/Math/Vec4.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Renderer/IRenderTarget.h>
#include <BECore/Renderer/ITexture.h>
#include <BECore/Renderer/Material/MaterialResource.h>
#include <BECore/Renderer/Render3D/Scene3D.h>
#include <BECore/Resource/ResourceHandle.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <Events/RenderEvents.h>
#include <Events/SubscriptionHolder.h>
#include <Widgets/AssetInspector/ModelPreview.h>
#include <cstdint>

namespace BECore {

    class IRenderer;

    /// What a MaterialPreview shows its material on: a shape made for it, or with `Model` a model a person picks
    CORE_ENUM(MaterialPreviewShape, uint8_t, Sphere, Cube, Quad, Model)

    /**
     * @brief The material of a `.material.xml` file as it is seen: a sprite material on a flat picture, any other on a shape drawn by a ModelPreview
     *
     * Each Render() draws the resource of the file as it is then, so what is written into it shows with nothing to call. A picked model stands in
     * its rest pose. The GPU objects of a shape are the ModelPreview's, so its rule of when they may be let go holds for SetShape(), SetModelPath()
     * and the destructor. The destructor and another renderer let the objects of a picture go too.
     */
    class MaterialPreview : public SubscriptionHolder {
    public:
        static constexpr StringView kNoMaterial = "The material could not be loaded; the log says why";
        static constexpr StringView kNoModel = "Pick a model to show the material on";
        static constexpr StringView kNoPicture = "The picture could not be loaded; the log says why";
        static constexpr StringView kNoTarget = "The renderer makes no picture to draw into";
        static constexpr StringView kNoMaterials = "This renderer draws no materials, so the picture is plain";
        static constexpr uint32_t kSpriteSide = 512;  ///< of the target of a sprite material, in pixels

        /// Opens with the sphere and, for a sprite material, the generated picture
        explicit MaterialPreview(PoolString path);
        ~MaterialPreview() override;

        /// Whether the material draws sprites: Render() then shows it on the flat picture, and the shape, the model and Turn() are not read
        [[nodiscard]] bool IsSpriteMaterial();

        /// The texture a sprite material is shown on, empty for a generated one with a transparent margin
        void SetPicturePath(PoolString path);
        [[nodiscard]] PoolString GetPicturePath() const {
            return _picturePath;
        }

        /// The per-sprite values the picture is drawn with, which are this view's and not the file's
        void SetValues(const Vec4& values) {
            _values = values;
        }
        [[nodiscard]] const Vec4& GetValues() const {
            return _values;
        }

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
         * @brief Draws the material into a target of the preview: the shape lit by @p lights without their shadow, or the picture of a sprite
         * material, which takes no light. A warmed call allocates nothing
         *
         * The picture is drawn through the 2D path, which leaves the back buffer as the renderer's target: call it before anything draws there.
         * @return the target, or null with the reason in `GetProblem`
         */
        const IRenderTarget* Render(IRenderer& renderer, const Lights3D& lights);

        /// Gives the targets back, in a frame that has not named them
        void ReleaseTarget();

        /// Why the last `Render` gave no picture; empty when it gave one
        [[nodiscard]] StringView GetProblem() const {
            return _problem;
        }

        /// What the picture of the last `Render` leaves out; empty when it is the material's
        [[nodiscard]] StringView GetNote() const {
            return _note;
        }

    private:
        /// Hands the view what `_shape` and `_modelPath` name
        void ShowShape();
        const IRenderTarget* RenderPicture(IRenderer& renderer);
        /// Lets go of the generated picture, after the renderer it is of is done with it
        void ReleaseGenerated();
        void OnDeviceReset(const RenderEvents::DeviceResetEvent& event);

        ResourceHandle<MaterialResource> _material;
        ModelPreview _view;
        ResourceHandle<ITexture> _picked;   // of `_picturePath`
        IntrusivePtr<ITexture> _generated;  // shown while no path is picked
        IntrusivePtr<IRenderTarget> _spriteTarget;
        PoolString _modelPath;
        PoolString _picturePath;
        StringView _problem;  // a literal or the view's
        StringView _note;     // a literal
        Vec4 _values;
        uint64_t _rendererId = 0;  // of the renderer the generated picture and the sprite target were asked of
        MaterialPreviewShape _shape = MaterialPreviewShape::Sphere;
        bool _isGeneratedAsked = false;  // a renderer that makes none is not asked in every frame
        bool _isTargetAsked = false;
    };

}  // namespace BECore
