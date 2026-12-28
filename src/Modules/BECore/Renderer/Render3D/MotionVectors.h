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

    /// How many moments the jitter of the temporal anti-aliasing takes to come round
    inline constexpr uint32_t kJitterLength = 8;

    namespace Details {

        /// The digits of @p index in @p base mirrored behind the point: the sequence of Halton, which fills 0 to 1 evenly
        [[nodiscard]] constexpr float Halton(uint32_t index, uint32_t base) {
            float value = 0.0f;
            float share = 1.0f;
            for (; index > 0; index /= base) {
                share /= static_cast<float>(base);
                value += share * static_cast<float>(index % base);
            }
            return value;
        }

        [[nodiscard]] constexpr float HaltonMean(uint32_t base) {
            float sum = 0.0f;
            for (uint32_t i = 1; i <= kJitterLength; ++i) {
                sum += Halton(i, base);
            }
            return sum / static_cast<float>(kJitterLength);
        }

    }  // namespace Details

    /// Where the picture of the moment @p key samples each pixel away from its centre, in pixels (u right, v down): within half a pixel, and
    /// nothing on average over kJitterLength keys that follow each other. A function of the key alone, so that a moment drawn again is drawn alike
    [[nodiscard]] constexpr Vec2 JitterOfKey(uint64_t key) {
        const uint32_t index = static_cast<uint32_t>(key % kJitterLength) + 1;  // the sequence starts at 1: 0 of it is a corner in every base
        return Vec2{Details::Halton(index, 2) - Details::HaltonMean(2), Details::Halton(index, 3) - Details::HaltonMean(3)};
    }

    /// @p viewProjection with everything it draws moved by @p jitter, a share of the picture (u right, v down), whatever its depth
    [[nodiscard]] inline Mat4 JitteredProjection(const Mat4& viewProjection, const Vec2& jitter) {
        Mat4 jittered = viewProjection;
        for (size_t column = 0; column < Mat4::kDimension; ++column) {
            jittered(0, column) += 2.0f * jitter.x * viewProjection(3, column);
            jittered(1, column) -= 2.0f * jitter.y * viewProjection(3, column);  // clip y is up, v down
        }
        return jittered;
    }

    /// A camera as one picture saw it
    struct CameraView {
        Camera3D camera;
        float aspect = 1.0f;  ///< width over height of the output

        [[nodiscard]] Mat4 ViewProjection() const {
            return camera.ProjectionMatrix(aspect) * camera.ViewMatrix();
        }
    };

    /// Whether the two see the same picture of the same scene
    [[nodiscard]] inline bool SameView(const CameraView& first, const CameraView& second) {
        const Camera3D& a = first.camera;
        const Camera3D& b = second.camera;
        return a.position == b.position && a.target == b.target && a.up == b.up && a.fovYRadians == b.fovYRadians && a.nearPlane == b.nearPlane && a.farPlane == b.farPlane &&
               first.aspect == second.aspect;
    }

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
    /// Reference of the shader for the tests, the engine does not call it
    [[nodiscard]] inline Vec2 UvOfClip(const Vec4& clip) {
        return Vec2{clip.x / clip.w * 0.5f + 0.5f, 0.5f - clip.y / clip.w * 0.5f};
    }

    /// The motion vector of what is at @p uv now and was at @p previousClip: the UV now minus the UV before. `MotionFrom()` of
    /// `config/shaders/Motion.slangh` is the same
    /// Reference of the shader for the tests, the engine does not call it
    [[nodiscard]] inline Vec2 MotionFrom(const Vec2& uv, const Vec4& previousClip) {
        if (!(previousClip.w > 0.0f)) {
            return Vec2{kOffPictureMotion, kOffPictureMotion};
        }
        return uv - UvOfClip(previousClip);
    }

    /// The motion vector of a point of the world that is at @p point and was at @p previousPoint, each seen by its camera; @p point is in
    /// front of the current one
    /// Reference of the shader for the tests, the engine does not call it
    [[nodiscard]] inline Vec2 PointMotion(const CameraView& current, const CameraView& previous, const Vec3& point, const Vec3& previousPoint) {
        return MotionFrom(UvOfClip(current.ViewProjection() * Vec4(point, 1.0f)), previous.ViewProjection() * Vec4(previousPoint, 1.0f));
    }

    /// The motion vector of the sky in the world direction @p direction, which is in front of the current camera
    /// Reference of the shader for the tests, the engine does not call it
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
        Optional<double> seconds;  ///< TemporalFrame::seconds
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
                _previousSeconds = _seconds;
                _hasPrevious = true;
            } else if (step == TemporalStep::Drop) {
                _hasPrevious = false;
            }
            _current = view;
            _wind = wind;
            if (step != TemporalStep::Repeat) {
                _seconds = moment.seconds;
            }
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

        /// The seconds from the previous moment to the current one; 0 when nothing says them: no previous moment, or one of the two without a
        /// time. A moment drawn again has the interval of its first drawing
        [[nodiscard]] float Interval() const {
            if (!_hasPrevious || !_seconds || !_previousSeconds) {
                return 0.0f;
            }
            return static_cast<float>(*_seconds - *_previousSeconds);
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
        Optional<double> _seconds;  ///< of the first Advance() of the current moment
        Optional<double> _previousSeconds;
        bool _hasPrevious = false;
    };

}  // namespace BECore
