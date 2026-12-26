#pragma once

#include <BECore/Math/Mat4.h>
#include <BECore/Math/Vec2.h>
#include <BECore/Math/Vec3.h>
#include <BECore/Math/Vec4.h>
#include <BECore/Renderer/Render3D/Camera3D.h>
#include <BECore/Renderer/Render3D/Wind3D.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <cstdint>

namespace BECore {

    /// The motion, on both axes, of what had no place on the previous picture (behind the previous camera): it puts the previous UV off the picture
    inline constexpr float kOffPictureMotion = 2.0f;

    /// The scale of the view PostView::Motion: a pixel shows 0.5 + motion * this in red and green
    inline constexpr float kMotionViewScale = 8.0f;

    /// A camera as one picture saw it
    struct CameraView {
        Camera3D camera;
        float aspect = 1.0f;  ///< width over height of the output

        [[nodiscard]] Mat4 ViewProjection() const {
            return camera.ProjectionMatrix(aspect) * camera.ViewMatrix();
        }
    };

    /**
     * @brief From the view space of @p current to the clip space of @p previous
     *
     * Made of the two turns and the way from one eye to the other, not of a matrix and an inverse: far from the origin the translations of the
     * two view matrices are large and would cancel badly
     */
    [[nodiscard]] inline Mat4 PreviousFromView(const CameraView& current, const CameraView& previous) {
        const Mat4 currentView = current.camera.ViewMatrix();
        const Mat4 previousView = previous.camera.ViewMatrix();
        Mat4 turn;
        for (size_t row = 0; row < Mat4::kDimension - 1; ++row) {
            for (size_t column = 0; column < Mat4::kDimension - 1; ++column) {
                float sum = 0.0f;
                for (size_t k = 0; k < Mat4::kDimension - 1; ++k) {
                    sum += previousView(row, k) * currentView(column, k);
                }
                turn(row, column) = sum;
            }
        }
        const Vec3 way = previousView.TransformDirection(current.camera.position - previous.camera.position);
        turn(0, 3) = way.x;
        turn(1, 3) = way.y;
        turn(2, 3) = way.z;
        return previous.camera.ProjectionMatrix(previous.aspect) * turn;
    }

    /// The UV of the picture (u right, v down from the top) of the clip position @p clip, whose w is above 0
    [[nodiscard]] inline Vec2 UvOfClip(const Vec4& clip) {
        return Vec2{clip.x / clip.w * 0.5f + 0.5f, 0.5f - clip.y / clip.w * 0.5f};
    }

    /// The motion vector of what is at @p uv now and was at @p previousClip: the UV now minus the UV before. `MotionFrom()` of
    /// `config/shaders/Motion.slangh` is the same
    [[nodiscard]] inline Vec2 MotionFrom(const Vec2& uv, const Vec4& previousClip) {
        if (!(previousClip.w > 0.0f)) {
            return Vec2{kOffPictureMotion, kOffPictureMotion};
        }
        return uv - UvOfClip(previousClip);
    }

    /// The motion vector of a point of the world that is at @p point and was at @p previousPoint, each seen by its camera; @p point is in
    /// front of the current one
    [[nodiscard]] inline Vec2 PointMotion(const CameraView& current, const CameraView& previous, const Vec3& point, const Vec3& previousPoint) {
        return MotionFrom(UvOfClip(current.ViewProjection() * Vec4(point, 1.0f)), previous.ViewProjection() * Vec4(previousPoint, 1.0f));
    }

    /// The motion vector of the sky in the world direction @p direction, which is in front of the current camera
    [[nodiscard]] inline Vec2 SkyMotion(const CameraView& current, const CameraView& previous, const Vec3& direction) {
        return MotionFrom(UvOfClip(current.ViewProjection() * Vec4(direction, 0.0f)), previous.ViewProjection() * Vec4(direction, 0.0f));
    }

    /// Which picture is drawn
    struct TemporalMoment {
        uint64_t frame = 0;    ///< TemporalFrame::frame, else the renderer's own count
        bool counted = false;  ///< the renderer counted it, so it is never the moment of a given key
        uint64_t cut = 0;      ///< TemporalFrame::cut
        uint32_t width = 0;    ///< of the picture, in pixels
        uint32_t height = 0;
    };

    /// What a picture does with what was remembered of the last one
    CORE_ENUM(TemporalStep, uint8_t,
              Drop,    ///< nothing of before applies: the first picture, or another cut or size
              Commit,  ///< another moment: what the last picture drew is the previous one now
              Repeat)  ///< the same moment drawn again: the previous one stays

    /// The cameras and the winds of this picture and of the moment before it
    class TemporalState {
    public:
        /// Takes the picture of @p moment as @p view sees it, in @p wind
        TemporalStep Advance(const TemporalMoment& moment, const CameraView& view, const WindConstants& wind = {}) {
            TemporalStep step = TemporalStep::Drop;
            if (_moment && _moment->cut == moment.cut && _moment->width == moment.width && _moment->height == moment.height) {
                step = _moment->frame == moment.frame && _moment->counted == moment.counted ? TemporalStep::Repeat : TemporalStep::Commit;
            }
            if (step == TemporalStep::Commit) {
                _previous = _current;
                _previousWind = _wind;
                _hasPrevious = true;
            } else if (step == TemporalStep::Drop) {
                _hasPrevious = false;
            }
            _current = view;
            _wind = wind;
            _moment = moment;
            return step;
        }

        [[nodiscard]] const CameraView& Current() const {
            return _current;
        }

        /// The camera of the previous moment; with none since the last drop, the current one, so that nothing moves
        [[nodiscard]] const CameraView& Previous() const {
            return _hasPrevious ? _previous : _current;
        }

        /// The wind of the previous moment; as Previous(), the current one with none
        [[nodiscard]] const WindConstants& PreviousWind() const {
            return _hasPrevious ? _previousWind : _wind;
        }

        /// The next Advance() drops
        void Drop() {
            _moment.reset();
        }

        /// Every position of the scene lost @p offset
        void ShiftOrigin(const Vec3& offset) {
            for (CameraView* view : {&_current, &_previous}) {
                view->camera.position = view->camera.position - offset;
                view->camera.target = view->camera.target - offset;
            }
            ShiftWindOrigin(_wind, offset);
            ShiftWindOrigin(_previousWind, offset);
        }

    private:
        Optional<TemporalMoment> _moment;  ///< of the last Advance()
        CameraView _current;
        CameraView _previous;
        WindConstants _wind;  ///< of the last Advance()
        WindConstants _previousWind;
        bool _hasPrevious = false;
    };

}  // namespace BECore
