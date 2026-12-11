#pragma once

#include <BECore/Math/Color.h>
#include <BECore/Math/Vec2.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/MoveOnlyFunction.h>
#include <cstdint>

namespace BECore::ClipTest {

    // The component of the clip tests, with a field of each kind a track writes and one for each reason a track is refused. The .gen.hpp is
    // generated from this header and included in ClipPlayTest.cpp only. The names are unique among all test headers: a type is found by its name.

    struct ClipProbeInner {
        BE_CLASS(ClipProbeInner)

        BE_REFLECT_FIELD float depth = 0.0f;
    };

    class ClipProbe : public IComponent {
        BE_CLASS(ClipProbe)
    public:
        BE_REFLECT_FIELD float _speed = 0.0f;
        BE_REFLECT_FIELD bool _visible = false;
        BE_REFLECT_FIELD Color _tint{255, 255, 255, 255};
        BE_REFLECT_FIELD Vec2 _offset{};
        BE_REFLECT_FIELD ClipProbeInner _inner;
        BE_REFLECT_FIELD BE_FIELD_ATTRS(readonly) float _locked = 0.0f;
        BE_REFLECT_FIELD BE_FIELD_ATTRS(hidden) float _secret = 0.0f;
        BE_REFLECT_FIELD BE_FIELD_ATTRS(range(0, 10)) float _bounded = 1.0f;
        BE_REFLECT_FIELD int32_t _count = 0;
        BE_REFLECT_FIELD Vector<float> _list;

        /// What `OnPropertyWritten` was told, in order; a case that counts allocations turns the record off
        Vector<String> written;
        bool recording = true;
        /// Runs inside `OnPropertyWritten`, so a case can call back into what is writing
        MoveOnlyFunction<void()> onWritten;

        void OnPropertyWritten(StringView field) override {
            if (recording) {
                written.emplace_back(field.data(), field.size());
            }
            if (onWritten) {
                onWritten();
            }
        }

        bool HasOnDraw() const override {
            return false;
        }
    };

    /// A second component of another node level, so a path can pick the type
    class ClipProbeOther : public IComponent {
        BE_CLASS(ClipProbeOther)
    public:
        BE_REFLECT_FIELD float _speed = 0.0f;

        bool HasOnDraw() const override {
            return false;
        }
    };

}  // namespace BECore::ClipTest
