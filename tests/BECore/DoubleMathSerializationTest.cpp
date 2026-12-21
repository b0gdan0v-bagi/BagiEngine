// The double math types through every serializer: a value a float cannot hold must come back bit for bit, in a field of a reflected struct as well as alone.

#include "DoubleMathSerializationTest.h"

#include <BECore/Control/JsonDeserializer.h>
#include <BECore/Math/Vec3.h>
#include <BECore/Reflection/BinaryDeserializer.h>
#include <BECore/Reflection/BinarySerializer.h>
#include <BECore/Reflection/HashSerializer.h>
#include <BECore/Reflection/SchemaHash.h>
#include <BECore/Reflection/TypeInfo.h>
#include <Common/MathTestSupport.h>
#include <Common/SerializedText.h>
#include <Generated/DoubleMathSerializationTest.gen.hpp>
#include <cmath>
#include <cstring>
#include <gtest/gtest.h>
#include <type_traits>

namespace BECore::Tests {

    using namespace DoubleMathTestData;

    namespace {

        // What a float cannot hold: a difference below its precision, a magnitude above its range, a value a float rounds
        const double kFine = 0.1 + 1e-12;
        constexpr double kHuge = 1e300;
        constexpr double kTiny = 1e-17;
        const double kOneUlpUp = std::nextafter(1.0, 2.0);

        template <typename T>
        Optional<T> RoundTripThroughBinary(const T& original) {
            BinarySerializer serializer;
            if (!serializer.BeginObject("value")) {
                return std::nullopt;
            }
            original.Serialize(serializer);
            serializer.EndObject();

            BinaryDeserializer deserializer;
            if (!deserializer.LoadFromBuffer(serializer.GetData()) || !deserializer.BeginObject("value")) {
                return std::nullopt;
            }
            T loaded;
            loaded.Deserialize(deserializer);
            deserializer.EndObject();
            return loaded;
        }

        template <typename T>
        Optional<T> RoundTripThroughJson(const T& original) {
            const String text = SerializedText(original);
            JsonDeserializer deserializer;
            if (!deserializer.Load(text)) {
                return std::nullopt;
            }
            T loaded;
            loaded.Deserialize(deserializer);
            if (!deserializer.GetErrors().empty()) {
                return std::nullopt;
            }
            return loaded;
        }

        /// Bits and not `==`: the comparison of doubles would let a rounding through
        template <typename T>
        bool SameBits(const T& a, const T& b) {
            static_assert(std::is_trivially_copyable_v<T>);
            return std::memcmp(&a, &b, sizeof(T)) == 0;
        }

        bool SameBits(const DblMathHolder& a, const DblMathHolder& b) {
            return SameBits(a.planar, b.planar) && SameBits(a.position, b.position) && SameBits(a.tint, b.tint) && SameBits(a.rotation, b.rotation) && SameBits(a.transform, b.transform) &&
                   a.path.size() == b.path.size() && (a.path.empty() || std::memcmp(a.path.data(), b.path.data(), a.path.size() * sizeof(Vec3d)) == 0);
        }

        template <typename T>
        void ExpectSameBits(const Optional<T>& loaded, const T& original, StringView format) {
            ASSERT_TRUE(loaded.has_value()) << String(format).c_str();
            EXPECT_TRUE(SameBits(*loaded, original)) << String(format).c_str();
        }

        template <typename T>
        void ExpectEveryFormatKeepsTheBits(const T& original) {
            ExpectSameBits(RoundTripThroughXml(original), original, "xml");
            ExpectSameBits(RoundTripThroughBinary(original), original, "binary");
            ExpectSameBits(RoundTripThroughJson(original), original, "json");
        }

        Mat4d MakeMatrix() {
            return Mat4d::FromColumns(Vec4d(kFine, kHuge, kTiny, 0.0), Vec4d(kOneUlpUp, -kFine, 3.0, kTiny), Vec4d(-kHuge, 0.5, kOneUlpUp, 1.0 / 3.0), Vec4d(kFine, 2.0, -3.0, 1.0 + 1e-15));
        }

        DblMathHolder MakeHolder() {
            DblMathHolder holder;
            holder.planar = Vec2d(kFine, kHuge);
            holder.position = Vec3d(kFine, kHuge, kTiny);
            holder.tint = Vec4d(kFine, kHuge, kTiny, kOneUlpUp);
            holder.rotation = Quatd(kFine, kTiny, kHuge, kOneUlpUp);
            holder.transform = MakeMatrix();
            holder.path = {Vec3d(1.0, 2.0, 3.0), Vec3d(kOneUlpUp, kFine, kTiny), Vec3d(-kHuge, 0.0, 1.0 / 3.0)};
            return holder;
        }

        template <typename T>
        uint64_t HashOf(const T& value) {
            HashSerializer hash;
            hash.BeginObject("value");
            value.Serialize(hash);
            hash.EndObject();
            return hash.Hash();
        }

    }  // namespace

    TEST(DoubleMathSerializationTest, Vec2dKeepsItsBitsInEveryFormat) {
        ExpectEveryFormatKeepsTheBits(Vec2d(kFine, kHuge));
        ExpectEveryFormatKeepsTheBits(Vec2d(kTiny, kOneUlpUp));
    }

    TEST(DoubleMathSerializationTest, Vec3dKeepsItsBitsInEveryFormat) {
        ExpectEveryFormatKeepsTheBits(Vec3d(kFine, kHuge, kTiny));
        ExpectEveryFormatKeepsTheBits(Vec3d(kOneUlpUp, -kHuge, 1.0 / 3.0));
    }

    TEST(DoubleMathSerializationTest, Vec4dKeepsItsBitsInEveryFormat) {
        ExpectEveryFormatKeepsTheBits(Vec4d(kFine, kHuge, kTiny, kOneUlpUp));
    }

    TEST(DoubleMathSerializationTest, QuatdKeepsItsBitsInEveryFormat) {
        ExpectEveryFormatKeepsTheBits(Quatd(kFine, kTiny, kHuge, kOneUlpUp));
    }

    TEST(DoubleMathSerializationTest, Mat4dKeepsItsBitsInEveryFormat) {
        ExpectEveryFormatKeepsTheBits(MakeMatrix());
    }

    TEST(DoubleMathSerializationTest, TheDefaultsOfTheTypesSurviveToo) {
        ExpectEveryFormatKeepsTheBits(Vec3d{});
        ExpectEveryFormatKeepsTheBits(Quatd::Identity());
        ExpectEveryFormatKeepsTheBits(Mat4d::Identity());
    }

    TEST(DoubleMathSerializationTest, AReflectedStructWithEveryDoubleTypeKeepsItsBitsInEveryFormat) {
        ExpectEveryFormatKeepsTheBits(MakeHolder());
    }

    // A content file that predates a field leaves it as the object had it: what the reader does not find it does not invent
    TEST(DoubleMathSerializationTest, AFieldMissingFromTheTextKeepsTheValueItHad) {
        JsonDeserializer deserializer;
        ASSERT_TRUE(deserializer.Load(R"({"position":{"x":0.1,"z":3}})"));
        DblMathHolder holder;
        holder.position = Vec3d(7.0, 8.0, 9.0);
        holder.Deserialize(deserializer);
        EXPECT_EQ(holder.position, Vec3d(0.1, 8.0, 3.0));
        EXPECT_EQ(holder.rotation, Quatd::Identity());
        EXPECT_EQ(holder.transform, Mat4d::Identity());
    }

    // A field turned from Vec3 into Vec3d reads what the float type wrote: the text of a float is a decimal a double reads exactly
    TEST(DoubleMathSerializationTest, ADoubleFieldReadsWhatItsFloatTwinWrote) {
        DblMathFloatField written;
        written.position = Vec3(0.5f, -2.0f, 1024.0f);

        const String text = SerializedText(written);
        JsonDeserializer deserializer;
        ASSERT_TRUE(deserializer.Load(text));
        DblMathDoubleField read;
        read.Deserialize(deserializer);
        EXPECT_TRUE(deserializer.GetErrors().empty());
        EXPECT_EQ(read.position, Vec3d(0.5, -2.0, 1024.0));
    }

    // A binary entry has its type: a double field does not read what a float field wrote, it says so, so a field turned into its double twin
    // is cooked again (the layout hash does not tell, see below)
    TEST(DoubleMathSerializationTest, ADoubleFieldRefusesTheBinaryOfItsFloatTwin) {
        DblMathFloatField written;
        written.position = Vec3(0.5f, -2.0f, 1024.0f);
        BinarySerializer serializer;
        serializer.BeginObject("value");
        written.Serialize(serializer);
        serializer.EndObject();

        BinaryDeserializer deserializer;
        ASSERT_TRUE(deserializer.LoadFromBuffer(serializer.GetData()));
        ASSERT_TRUE(deserializer.BeginObject("value"));
        DblMathDoubleField read;
        read.position = Vec3d(7.0, 8.0, 9.0);
        read.Deserialize(deserializer);
        deserializer.EndObject();
        EXPECT_FALSE(deserializer.GetErrors().empty());
        EXPECT_EQ(read.position, Vec3d(7.0, 8.0, 9.0));
    }

    TEST(DoubleMathSerializationTest, TheHashOfAValueMovesWithAnyBitOfItsFields) {
        const DblMathHolder holder = MakeHolder();
        EXPECT_EQ(HashOf(holder), HashOf(MakeHolder()));

        const auto expectMoved = [&](auto change) {
            DblMathHolder other = holder;
            change(other);
            EXPECT_NE(HashOf(other), HashOf(holder));
        };
        expectMoved([](DblMathHolder& h) { h.planar.y = std::nextafter(h.planar.y, 0.0); });
        expectMoved([](DblMathHolder& h) { h.position.z = 2.0 * kTiny; });
        expectMoved([](DblMathHolder& h) { h.tint.w = std::nextafter(h.tint.w, 2.0); });
        expectMoved([](DblMathHolder& h) { h.rotation.x = std::nextafter(h.rotation.x, 1.0); });
        expectMoved([](DblMathHolder& h) { h.transform(3, 3) = std::nextafter(h.transform(3, 3), 2.0); });
        expectMoved([](DblMathHolder& h) { h.path[1].x = 1.0; });
        expectMoved([](DblMathHolder& h) { h.path.pop_back(); });
    }

    TEST(DoubleMathSerializationTest, AFloatAndADoubleOfTheSameValueHashDifferently) {
        EXPECT_NE(HashOf(Vec3(1.0f, 2.0f, 3.0f)), HashOf(Vec3d(1.0, 2.0, 3.0)));
    }

    // The layout hash names the kind of an opaque field and not its type (Reflection/SchemaHash.h), so Vec3 and Vec3d are one layout there
    // as Vec2 and Vec3 are: the stamp of a file does not tell a float field from its double twin
    TEST(DoubleMathSerializationTest, TheLayoutHashDoesNotTellAFloatFieldFromItsDoubleTwin) {
        EXPECT_EQ(ComputeLayoutHash(MakeTypeInfo<DblMathFloatField>()), ComputeLayoutHash(MakeTypeInfo<DblMathDoubleField>()));
    }

}  // namespace BECore::Tests
