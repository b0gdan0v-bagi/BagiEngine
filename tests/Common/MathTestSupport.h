#pragma once

#include <BECore/Math/Quat.h>
#include <BECore/Math/Vec3.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Reflection/XmlSerializer.h>
#include <BECore/Types/Types.h>
#include <gtest/gtest.h>
#include <type_traits>

namespace BECore::Tests {

    /// The default tolerance of ExpectVecNear: the error a float rotation of a unit vector stays within
    inline constexpr float kVecTolerance = 1e-5f;

    /// The default tolerance of ExpectVecNear and ExpectQuatNear for a component of type @p TScalar
    template <typename TScalar>
    inline constexpr TScalar kDefaultTolerance{};
    template <>
    inline constexpr float kDefaultTolerance<float> = kVecTolerance;
    template <>
    inline constexpr double kDefaultTolerance<double> = 1e-12;

    /// The type comes from @p actual alone, so @p expected may be a braced list; a braced @p actual is a Vec3.
    /// A type with `w` is refused: its `w` would go unchecked
    template <typename TVec = Vec3>
    requires(!requires(TVec v) { v.w; }) void ExpectVecNear(const TVec& actual, const std::type_identity_t<TVec>& expected, decltype(TVec::x) tolerance = kDefaultTolerance<decltype(TVec::x)>) {
        EXPECT_NEAR(actual.x, expected.x, tolerance);
        EXPECT_NEAR(actual.y, expected.y, tolerance);
        EXPECT_NEAR(actual.z, expected.z, tolerance);
    }

    /// Component by component: `q` and `-q` differ here, though they are one rotation
    template <typename TQuat = Quat>
    void ExpectQuatNear(const TQuat& actual, const std::type_identity_t<TQuat>& expected, decltype(TQuat::w) tolerance = kDefaultTolerance<decltype(TQuat::w)>) {
        EXPECT_NEAR(actual.x, expected.x, tolerance);
        EXPECT_NEAR(actual.y, expected.y, tolerance);
        EXPECT_NEAR(actual.z, expected.z, tolerance);
        EXPECT_NEAR(actual.w, expected.w, tolerance);
    }

    /// The visitor of a math compound's VisitProperties: adds one to every component of type @p TValue and records the names in the order of
    /// the visit, so a test sees both the order and that the visit edits the component it names
    template <typename TValue>
    struct StepVisitor {
        Vector<String> names;

        bool Visit(const char* name, TValue& value) {
            names.push_back(name);
            value += TValue{1};
            return true;
        }
    };

    /// @p original written by XmlSerializer and read back by XmlDeserializer; nullopt when the written text does not load back
    template <typename T>
    Optional<T> RoundTripThroughXml(const T& original) {
        XmlSerializer serializer;
        if (!serializer.BeginObject("value")) {
            return std::nullopt;
        }
        original.Serialize(serializer);
        serializer.EndObject();

        XmlDeserializer deserializer;
        if (!deserializer.LoadFromString(serializer.SaveToString()) || !deserializer.BeginObject("value")) {
            return std::nullopt;
        }
        T loaded;
        loaded.Deserialize(deserializer);
        deserializer.EndObject();
        return loaded;
    }

}  // namespace BECore::Tests
