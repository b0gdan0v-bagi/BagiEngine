#pragma once

#include <BECore/Math/Affine2D.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Renderer/IRenderTarget.h>
#include <BECore/Skeleton2D/SkeletonData.h>
#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore {

    class IRenderer;

    /**
     * @brief A `.skeleton.xml` played and drawn into a square render target of its own, with no scene and no component
     *
     * The skeleton is read at the first call that needs it. One with clips opens playing its first; a clip loops. It has its own animator, pose,
     * `SkeletonSpriteSet` (bound through the `TextureLibrary`, so the sprites are the library's) and batch builder.
     *
     * The picture is fitted once: the bounds of the setup pose, drawn as the skins on say, are scaled into the target with a margin and centred. A
     * clip that leaves them is cut by the target; the view does not rescale every frame, which would make a walk cycle breathe.
     *
     * It holds the textures of the last renderer it drew on: the destructor, `Reload` and another renderer let them go, after the renderer's
     * `WaitIdle`. So all three belong between two frames or before the frame's first draw of this preview.
     */
    class SkeletonPreview {
    public:
        static constexpr uint32_t kSide = 512;  ///< of the target, in pixels
        static constexpr size_t kEventRing = 8;
        static constexpr StringView kNotLoaded = "The skeleton could not be loaded; the log says why";
        static constexpr StringView kNothingToFit = "The setup pose draws nothing to fit the picture to: none of its slots shows a sprite that the Sprite Library has";
        static constexpr StringView kNoTarget = "The renderer cannot make a target to draw the skeleton into";

        /// An event of a clip that a step passed, by the names of the file
        struct PassedEvent {
            PoolString name;
            PoolString clip;
        };

        explicit SkeletonPreview(PoolString path);
        SkeletonPreview(const SkeletonPreview&) = delete;
        SkeletonPreview& operator=(const SkeletonPreview&) = delete;
        ~SkeletonPreview();

        /// The next call reads the file again. The clip of the same name stays selected, as do the rest pose, the pause and the skins by name
        void Reload();

        /// Null for a skeleton that did not load
        [[nodiscard]] const SkeletonData* GetData();

        /// Shows a clip of `GetData()` from its start, or the setup pose; a pause stays. An index that is no clip does nothing
        void SelectClip(Optional<uint32_t> clip);
        /// None: the setup pose, or nothing is read
        [[nodiscard]] Optional<uint32_t> GetClip() const;

        void SetPlaying(bool playing);
        [[nodiscard]] bool IsPlaying() const {
            return _isPlaying;
        }

        /// Pauses and shows the clip at @p seconds, kept inside it, so its end is its last pose and not the start of the loop
        void Seek(float seconds);
        /// Seconds into the clip
        [[nodiscard]] float GetTime() const;

        /// Plays on; nothing while paused. Remembers the events the step passed
        void Advance(float seconds);

        /// Puts the skin @p skin of `GetData()` on or off; skin 0 is always on. An index that is no skin does nothing
        void SetSkinOn(uint32_t skin, bool on);
        [[nodiscard]] bool IsSkinOn(uint32_t skin) const;

        /// The events the last steps passed, the newest first; at most `kEventRing`, cleared by `SelectClip` and `Reload`
        [[nodiscard]] size_t GetPassedCount() const {
            return _passedCount;
        }
        [[nodiscard]] const PassedEvent& GetPassed(size_t newestFirst) const;

        /// The world map of every bone in the pose of this moment; empty while nothing is read
        [[nodiscard]] Span<const Affine2D> GetBoneMaps() const;

        /// The sprites the data names and how many of them the library gave a picture; the second is 0 until a `Render` bound the set
        [[nodiscard]] uint32_t GetSpriteCount() const;
        [[nodiscard]] uint32_t GetResolvedCount() const;
        /// For an index below `GetSpriteCount()`: the sprite's name in the library and whether the last bind found a picture for it
        [[nodiscard]] PoolString GetSpriteName(uint32_t index) const;
        [[nodiscard]] bool IsSpriteResolved(uint32_t index) const;

        /**
         * @brief Draws the pose into the preview's target
         *
         * The renderer's target is the back buffer afterwards, so call it before anything draws there; its view transform and opacity are put back.
         * A renderer that made no target is not asked again until another renderer or a `ReleaseTarget`.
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
        struct Skeleton;

        Skeleton* Read();
        void ApplySkins();
        void BindSprites(IRenderer& renderer);
        Optional<Affine2D> MakeFit();
        void ReleaseGpu();
        void Remember(PoolString name, PoolString clip);

        PoolString _path;
        UniquePtr<Skeleton> _skeleton;  // null: not read, or it did not load
        IntrusivePtr<IRenderTarget> _target;
        StringView _problem;
        PoolString _clipName;         // of the clip the person last had, found again after a reload
        Vector<PoolString> _skinsOn;  // by name, besides the default skin
        Optional<Affine2D> _fit;      // setup pose space to target pixels; none: nothing to fit
        Array<PassedEvent, kEventRing> _passed;
        size_t _passedCount = 0;
        size_t _passedNext = 0;       // where the next event goes
        uint64_t _rendererId = 0;     // of the renderer the textures and the target are of
        uint32_t _boundRevision = 0;  // of the `TextureLibrary` the set was bound at
        bool _isRead = false;
        bool _isPlaying = true;
        bool _isRestChosen = false;
        bool _isBound = false;
        bool _isFitStale = true;
        bool _isTargetAsked = false;
    };

}  // namespace BECore
