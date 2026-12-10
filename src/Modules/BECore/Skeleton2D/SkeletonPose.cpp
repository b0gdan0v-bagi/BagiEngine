#include "SkeletonPose.h"

#include <cmath>
#include <numbers>

namespace BECore {

    namespace {

        constexpr float kDegreesToRadians = std::numbers::pi_v<float> / 180.0f;

        /// Below this a parent axis has no direction to keep or to remove: its length squared
        constexpr float kMinAxisLengthSquared = 1e-12f;

        /// The map of a bone in its parent's space, written from the axes so that the shears stay what the data says
        Affine2D MakeLocalMap(const SkeletonBoneLocal& local) {
            const float xAngle = (local.rotation + local.shearX) * kDegreesToRadians;
            const float yAngle = (local.rotation + local.shearY) * kDegreesToRadians;
            return {{std::cos(xAngle) * local.scaleX, std::sin(xAngle) * local.scaleX}, {-std::sin(yAngle) * local.scaleY, std::cos(yAngle) * local.scaleY}, {local.x, local.y}};
        }

        float LengthSquared(Vec2 axis) {
            return axis.x * axis.x + axis.y * axis.y;
        }

        /// The part of the parent's map that reaches the child's axes; its origin is never used (the child's place always goes through the whole map)
        Affine2D ParentLinearPart(const Affine2D& parent, SkeletonInherit inherit) {
            switch (inherit) {
                case SkeletonInherit::OnlyTranslation:
                    return Affine2D::Identity();
                case SkeletonInherit::NoRotation:
                    if (LengthSquared(parent.axisX) < kMinAxisLengthSquared || LengthSquared(parent.axisY) < kMinAxisLengthSquared) {
                        return Affine2D::Identity();
                    } else {
                        // Turn the map by minus the heading of its x axis, which is then along +X and keeps its length
                        const float length = std::sqrt(LengthSquared(parent.axisX));
                        const float cosine = parent.axisX.x / length;
                        const float sine = parent.axisX.y / length;
                        return {{length, 0.0f}, {cosine * parent.axisY.x + sine * parent.axisY.y, -sine * parent.axisY.x + cosine * parent.axisY.y}, {}};
                    }
                case SkeletonInherit::NoScale:
                    if (LengthSquared(parent.axisX) < kMinAxisLengthSquared || LengthSquared(parent.axisY) < kMinAxisLengthSquared) {
                        return Affine2D::Identity();
                    } else {
                        // Each axis to unit length: the heading and the angle between the axes stay
                        const float xLength = std::sqrt(LengthSquared(parent.axisX));
                        const float yLength = std::sqrt(LengthSquared(parent.axisY));
                        return {parent.axisX * (1.0f / xLength), parent.axisY * (1.0f / yLength), {}};
                    }
                case SkeletonInherit::Normal:
                default:
                    return {parent.axisX, parent.axisY, {}};
            }
        }

    }  // namespace

    SkeletonPose::SkeletonPose(const SkeletonData& data) : _data(&data) {
        _locals.resize(data.bones.size());
        _world.resize(data.bones.size());
        _slotColors.resize(data.slots.size());
        _slotAttachments.resize(data.slots.size());
        _drawOrder.resize(data.slots.size());
        ResetToSetup();
        ComputeWorld();
    }

    void SkeletonPose::ResetToSetup() {
        for (size_t i = 0; i < _data->bones.size(); ++i) {
            const SkeletonBone& bone = _data->bones[i];
            SkeletonBoneLocal& local = _locals[i];
            local.x = bone.x;
            local.y = bone.y;
            local.rotation = bone.rotation;
            local.scaleX = bone.scaleX;
            local.scaleY = bone.scaleY;
            local.shearX = bone.shearX;
            local.shearY = bone.shearY;
        }
        for (size_t i = 0; i < _data->slots.size(); ++i) {
            _slotColors[i] = _data->slots[i].color;
            _slotAttachments[i] = _data->slots[i].attachment;
            _drawOrder[i] = static_cast<uint32_t>(i);
        }
    }

    void SkeletonPose::ComputeWorld() {
        for (size_t i = 0; i < _data->bones.size(); ++i) {
            const SkeletonBone& bone = _data->bones[i];
            const Affine2D local = MakeLocalMap(_locals[i]);
            if (bone.parent < 0) {
                _world[i] = local;
                continue;
            }
            const Affine2D& parent = _world[static_cast<size_t>(bone.parent)];
            const Affine2D linear = ParentLinearPart(parent, bone.inherit);
            _world[i] = {linear.TransformDirection(local.axisX), linear.TransformDirection(local.axisY), parent.TransformPoint(local.origin)};
        }
    }

}  // namespace BECore
