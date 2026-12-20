// The double math types in front of a client: written natively by the generated JSON writer, and set and read back through the scene control with their full precision.

#include <BECore/Control/JsonDeserializer.h>
#include <BECore/Control/JsonWriteMath.h>
#include <BECore/Control/JsonWriteReflect.h>
#include <BECore/Control/JsonWriter.h>
#include <BECore/DoubleMathControlTypes.h>
#include <BECore/SceneControlPutFixture.h>
#include <Common/AllocCheck.h>
#include <Common/Require.h>
#include <Generated/DoubleMathControlTypes.gen.hpp>
#include <cstring>
#include <gtest/gtest.h>
#include <type_traits>

namespace BECore::Tests {

    using namespace DoubleMathControlData;

    namespace {

        // What a float cannot hold: a difference below its precision, a magnitude above its range, a value a float rounds
        const double kFine = 0.1 + 1e-12;
        constexpr double kHuge = 1e300;
        constexpr double kTiny = -1e-17;

        /// Bits and not `==`: the comparison of doubles would let a rounding through
        template <typename T>
        bool SameBits(const T& a, const T& b) {
            static_assert(std::is_trivially_copyable_v<T>);
            return std::memcmp(&a, &b, sizeof(T)) == 0;
        }

        Mat4d MakeMatrix() {
            return Mat4d::FromColumns(Vec4d(kFine, kHuge, kTiny, 0.0), Vec4d(1.0, -kFine, 3.0, kTiny), Vec4d(-kHuge, 0.5, 1.0, 1.0 / 3.0), Vec4d(kFine, 2.0, -3.0, 1.0));
        }

        /// `MakeMatrix()` as the writer prints it
        constexpr StringView kMatrixText = R"({"m00":0.10000000000100001,"m01":1.0,"m02":-1e+300,"m03":0.10000000000100001,"m10":1e+300,"m11":-0.10000000000100001,"m12":0.5,"m13":2.0,)"
                                           R"("m20":-1e-17,"m21":3.0,"m22":1.0,"m23":-3.0,"m30":0.0,"m31":-1e-17,"m32":0.3333333333333333,"m33":1.0})";

        constexpr StringView kIdentityText =
            R"({"m00":1.0,"m01":0.0,"m02":0.0,"m03":0.0,"m10":0.0,"m11":1.0,"m12":0.0,"m13":0.0,"m20":0.0,"m21":0.0,"m22":1.0,"m23":0.0,"m30":0.0,"m31":0.0,"m32":0.0,"m33":1.0})";

        DblControlFields MakeFields() {
            DblControlFields fields;
            fields.planar = Vec2d(kFine, kHuge);
            fields.position = Vec3d(kFine, kHuge, kTiny);
            fields.tint = Vec4d(kFine, kHuge, kTiny, 0.5);
            fields.rotation = Quatd(kFine, kTiny, kHuge, 1.0);
            fields.transform = MakeMatrix();
            fields.maybePosition = Vec3d(kTiny, kFine, 2.0);
            fields.outline = {Vec2d(1.0, 2.0), Vec2d(kFine, kTiny)};
            return fields;
        }

        String Written(const DblControlFields& fields) {
            String out;
            JsonWriter writer(out);
            fields.WriteJson(writer);
            EXPECT_TRUE(writer.IsComplete());
            return out;
        }

        /// The same object written member by member through the bridge: the `Serialize` of each field into a scratch text
        String WrittenByTheBridge(const DblControlFields& fields) {
            String out;
            JsonWriter writer(out);
            writer.BeginObject();
            // Keys in byte order, as the generated writer has them; an absent Optional is no key
            if (fields.maybePosition.has_value()) {
                JsonWrite::WriteSerializedMember(writer, "maybePosition", [&](ISerializer& s) { Ser::Save(s, *fields.maybePosition, "maybePosition"); });
            }
            JsonWrite::WriteSerializedMember(writer, "outline", [&](ISerializer& s) { Ser::Save(s, fields.outline, "outline"); });
            JsonWrite::WriteSerializedMember(writer, "planar", [&](ISerializer& s) { Ser::Save(s, fields.planar, "planar"); });
            JsonWrite::WriteSerializedMember(writer, "position", [&](ISerializer& s) { Ser::Save(s, fields.position, "position"); });
            JsonWrite::WriteSerializedMember(writer, "rotation", [&](ISerializer& s) { Ser::Save(s, fields.rotation, "rotation"); });
            JsonWrite::WriteSerializedMember(writer, "tint", [&](ISerializer& s) { Ser::Save(s, fields.tint, "tint"); });
            JsonWrite::WriteSerializedMember(writer, "transform", [&](ISerializer& s) { Ser::Save(s, fields.transform, "transform"); });
            writer.EndObject();
            return out;
        }

        static_assert(JsonWrite::HasWriteMath<Vec2d> && JsonWrite::HasWriteMath<Vec3d> && JsonWrite::HasWriteMath<Vec4d> && JsonWrite::HasWriteMath<Quatd> && JsonWrite::HasWriteMath<Mat4d>);

    }  // namespace

    TEST(DoubleMathControlTest, CompileTimeChecks) {}

    TEST(DoubleMathControlTest, TheGeneratedWriterWritesTheDoubleTypesWithTheirShortestRoundTripText) {
        const String expected = Format(
            R"({{"maybePosition":{{"x":-1e-17,"y":0.10000000000100001,"z":2.0}},"outline":[{{"x":1.0,"y":2.0}},{{"x":0.10000000000100001,"y":-1e-17}}],"planar":{{"x":0.10000000000100001,"y":1e+300}},)"
            R"("position":{{"x":0.10000000000100001,"y":1e+300,"z":-1e-17}},"rotation":{{"w":1.0,"x":0.10000000000100001,"y":-1e-17,"z":1e+300}},)"
            R"("tint":{{"w":0.5,"x":0.10000000000100001,"y":1e+300,"z":-1e-17}},"transform":{}}})",
            kMatrixText);

        EXPECT_EQ(Written(MakeFields()), expected);
    }

    TEST(DoubleMathControlTest, TheNativeWriterGivesTheBytesOfTheBridge) {
        DblControlFields absent = MakeFields();
        absent.maybePosition.reset();

        EXPECT_EQ(Written(MakeFields()), WrittenByTheBridge(MakeFields()));
        EXPECT_EQ(Written(absent), WrittenByTheBridge(absent));
        EXPECT_EQ(Written(DblControlFields{}), WrittenByTheBridge(DblControlFields{}));
    }

    TEST(DoubleMathControlTest, TheSecondWriteAllocatesNothing) {
        const DblControlFields fields = MakeFields();
        String out;
        out.reserve(4096);
        {
            JsonWriter writer(out);
            fields.WriteJson(writer);
        }
        const String first = out;
        const char* const data = out.data();
        out.clear();

        ExpectNoAllocations([&] {
            JsonWriter writer(out);
            fields.WriteJson(writer);
        });

        EXPECT_EQ(out, first);
        EXPECT_EQ(out.data(), data);
    }

    TEST(DoubleMathControlTest, TheWrittenTextReadsBackBitForBit) {
        const DblControlFields original = MakeFields();
        const String text = Written(original);
        JsonDeserializer reader;
        ASSERT_TRUE(reader.Load(text));

        DblControlFields loaded;
        loaded.Deserialize(reader);

        EXPECT_FALSE(reader.HasErrors()) << text.c_str();
        EXPECT_TRUE(SameBits(loaded.planar, original.planar));
        EXPECT_TRUE(SameBits(loaded.position, original.position));
        EXPECT_TRUE(SameBits(loaded.tint, original.tint));
        EXPECT_TRUE(SameBits(loaded.rotation, original.rotation));
        EXPECT_TRUE(SameBits(loaded.transform, original.transform));
        ASSERT_TRUE(loaded.maybePosition.has_value());
        EXPECT_TRUE(SameBits(*loaded.maybePosition, *original.maybePosition));
        ASSERT_EQ(loaded.outline.size(), original.outline.size());
        EXPECT_EQ(std::memcmp(loaded.outline.data(), original.outline.data(), original.outline.size() * sizeof(Vec2d)), 0);
    }

    namespace {

        constexpr const char* kSceneConfig = R"(<SceneManager><scenes><scene type="Scene" name="Main"><nodes>
  <node name="Probe"><components>
    <component type="DblControlComponent" />
  </components></node>
</nodes></scene></scenes></SceneManager>
)";

        constexpr StringView kZeroPosition = R"("position":{"x":0.0,"y":0.0,"z":0.0})";
        constexpr StringView kIdentityRotation = R"("rotation":{"w":1.0,"x":0.0,"y":0.0,"z":0.0})";

        class DoubleMathControlPutTest : public ScenePutFixture {
        protected:
            void SetUp() override {
                LoadScene(kSceneConfig);
            }

            DblControlComponent& Probe() {
                return Require(Node("Probe").GetComponent<DblControlComponent>());
            }
        };

    }  // namespace

    TEST_F(DoubleMathControlPutTest, AFieldOfADoubleTypeIsSetAndAnsweredWithItsFullPrecision) {
        String edited = With(Snapshot("Probe"), kZeroPosition, R"("position":{"x":0.10000000000100001,"y":1e+300,"z":-1e-17})");
        edited = With(edited, kIdentityRotation, R"("rotation":{"w":1.0,"x":0.10000000000100001,"y":-1e-17,"z":1e+300})");
        edited = With(edited, Format(R"("transform":{})", kIdentityText), Format(R"("transform":{})", kMatrixText));

        const ControlReply reply = Put("Probe", edited);

        ASSERT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
        EXPECT_EQ(BoolOf(reply.Result(), "changed"), true);
        EXPECT_TRUE(SameBits(Probe().position, Vec3d(kFine, kHuge, kTiny)));
        EXPECT_TRUE(SameBits(Probe().rotation, Quatd(kFine, kTiny, kHuge, 1.0)));
        EXPECT_TRUE(SameBits(Probe().transform, MakeMatrix()));
        EXPECT_EQ(Snapshot("Probe"), edited);
    }

    TEST_F(DoubleMathControlPutTest, AValueThatIsNoNumberIsRefusedAndTheOldOneStays) {
        ASSERT_TRUE(Put("Probe", With(Snapshot("Probe"), kZeroPosition, R"("position":{"x":1.5,"y":2.5,"z":3.5})")).IsOk());
        const String placed = Snapshot("Probe");

        ExpectRefused("Probe", With(placed, R"("x":1.5)", R"("x":"1.5")"), "bad_snapshot", "components[0].position");
        ExpectRefused("Probe", With(placed, R"("x":1.5)", R"("x":null)"), "bad_snapshot", "components[0].position");

        EXPECT_TRUE(SameBits(Probe().position, Vec3d(1.5, 2.5, 3.5)));
        EXPECT_EQ(Snapshot("Probe"), placed);
    }

}  // namespace BECore::Tests
