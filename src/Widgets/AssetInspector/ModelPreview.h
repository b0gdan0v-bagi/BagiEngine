#pragma once

#include <BECore/Math/Vec3.h>
#include <BECore/Model/ModelData.h>
#include <BECore/Model/ModelRenderData.h>
#include <BECore/Model/ModelResource.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Renderer/IRenderTarget.h>
#include <BECore/Renderer/Material/MaterialResource.h>
#include <BECore/Renderer/Render3D/Renderer3D.h>
#include <BECore/Renderer/Render3D/Scene3D.h>
#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore {

    class IRenderer;

    /**
     * @brief A model played and drawn into a square render target of its own, with no scene and no component
     *
     * The model is a `.glb`, read at the first call that needs it, or one that is in memory. One with clips opens playing its first; a clip loops.
     * The camera frames the box of the rest pose and looks at it from +Z, the front of glTF, until `Turn` or `SetView` orbits it; it does not follow
     * a clip. The light goes with the camera unless `SetLights` gave others, and casts no shadow.
     *
     * It holds GPU objects of the last renderer it drew on: the destructor, `Reload`, `SetModel` and another renderer let them go, after the
     * renderer's `WaitIdle`. So all four belong between two frames or before the frame's first 3D draw of this preview.
     */
    class ModelPreview {
    public:
        static constexpr uint32_t kSide = 1024;  ///< of the target, in pixels
        static constexpr StringView kNotLoaded = "The model could not be loaded; the log says why";

        explicit ModelPreview(PoolString path);
        /// Shows @p model, such as one of ModelResource::Create(), in place of a file; a `Failed` one is a model that did not load
        explicit ModelPreview(IntrusivePtr<ModelResource> model);
        ModelPreview(const ModelPreview&) = delete;
        ModelPreview& operator=(const ModelPreview&) = delete;
        ~ModelPreview();

        /// The next call reads the file again. The clip of the same name stays selected, as do the rest pose, the pause and the view
        void Reload();

        /// Shows @p model from now on in place of what it showed. The view, the material, the lights and the target stay
        void SetModel(IntrusivePtr<ModelResource> model);

        /// Draws every surface with @p material in place of the model's own (OverrideModelMaterials()); null: the model's own
        void SetMaterial(IntrusivePtr<MaterialResource> material);

        /// Lights the model with @p lights, which stay where they are in the world, in place of the preview's own; their shadow is not drawn
        void SetLights(const Lights3D& lights);

        /// Null for a model that did not load
        [[nodiscard]] const ModelData* GetData();

        /// Shows a clip of `GetData()` from its start, or the rest pose; a pause stays. An index that is no clip does nothing
        void SelectClip(Optional<uint32_t> clip);
        /// None: the rest pose, or nothing is read
        [[nodiscard]] Optional<uint32_t> GetClip() const;

        void SetPlaying(bool playing);
        [[nodiscard]] bool IsPlaying() const {
            return _isPlaying;
        }

        /// Pauses and shows the clip at @p seconds, kept inside it, so its end is its last pose and not the start of the loop
        void Seek(float seconds);
        /// Seconds into the clip
        [[nodiscard]] float GetTime() const;

        /// Plays on; nothing while paused
        void Advance(float seconds);

        /// Orbits the camera, in radians: @p yaw about the model's up, @p pitch above the horizon, kept short of the poles
        void Turn(float yaw, float pitch);
        /// Puts the camera where `Turn` would take it from the front, whatever it was turned to
        void SetView(float yaw, float pitch);

        /// The matrix of every node in the pose of this moment; empty while nothing is read
        [[nodiscard]] Span<const Mat4> GetNodeMatrices() const;

        /// What `Render` draws now. It has no instance before a `Render` made the model's GPU form
        const Scene3D& FillScene();

        /**
         * @brief Draws the pose into the preview's target
         *
         * A renderer that refused the model or a target is not asked again until another renderer or, for the model, a `Reload`.
         * @return the target, or null with the reason in `GetProblem`
         */
        const IRenderTarget* Render(IRenderer& renderer);

        /// Gives the target back, in a frame that has not named it
        void ReleaseTarget();

        /// Why the last `Render` gave no picture; empty when it gave one
        [[nodiscard]] StringView GetProblem() const {
            return _problem;
        }

    private:
        struct Model;

        Model* Read();
        void ReleaseModelOnGpu();
        void PlaceCamera();

        PoolString _path;                          // of the file; empty when `_given` is shown
        IntrusivePtr<ModelResource> _given;        // the model that is in memory
        IntrusivePtr<MaterialResource> _material;  // over the model's surfaces; null: none
        UniquePtr<Model> _model;                   // null: not read, or it did not load
        IntrusivePtr<ModelRenderData> _renderData;
        IntrusivePtr<IRenderTarget> _target;
        Renderer3D _renderer3D;
        Scene3D _scene;
        String _refusal;       // why the renderer refused the model; empty: it did not
        StringView _problem;   // a literal or `_refusal`
        PoolString _clipName;  // of the clip the person last had, found again after a reload
        Vec3 _center;          // of the box the camera frames
        float _radius = 1.0f;  // of the sphere around that box
        float _yaw = 0.0f;
        float _pitch = 0.0f;
        uint64_t _rendererId = 0;  // of the renderer the GPU objects, the refusal and the target are of
        bool _isRead = false;
        bool _isPlaying = true;
        bool _isRestChosen = false;
        bool _isRenderDataAsked = false;
        bool _isTargetAsked = false;
        bool _hasGivenLights = false;
    };

}  // namespace BECore
