// The script host (BECore/Scripting/ScriptHost.h) without a script language: handles and their lifetimes, reads, writes with the rules of
// SetProperty, and no allocation on the paths a script takes every frame.

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/BinarySerializer.h>
#include <BECore/Reflection/MethodCall.h>
#include <BECore/Reflection/PropertyAccess.h>
#include <BECore/ScriptTestTypes.h>
#include <BECore/Scripting/ScriptHost.h>
#include <BECore/UI/UIThemes.h>
#include <Common/AllocCheck.h>
#include <Common/FreshText.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Generated/ScriptTestTypes.gen.hpp>
#include <gtest/gtest.h>
#include <limits>

namespace BECore::Tests {

    using namespace ScriptTestData;

    namespace {

        StringView NameOf(ScriptStatus status) {
            return EnumUtils<ScriptStatus>::ToString(status);
        }

        template <typename T>
        StringView CodeOf(const std::expected<T, ScriptError>& result) {
            return result.has_value() ? StringView("ok") : NameOf(result.error().code);
        }

        /// The value a read gave, or a default-made one with a failure of the case
        template <typename T>
        T Held(const std::expected<ScriptValue, ScriptError>& result) {
            if (!result.has_value()) {
                ADD_FAILURE() << result.error().message.c_str();
                return T{};
            }
            const T* held = std::get_if<T>(&*result);
            if (held == nullptr) {
                ADD_FAILURE() << "the value is of another type, alternative " << result->index();
                return T{};
            }
            return *held;
        }

        ScriptHandle HandleOf(const std::expected<ScriptHandle, ScriptError>& result) {
            if (!result.has_value()) {
                ADD_FAILURE() << result.error().message.c_str();
                return {};
            }
            return *result;
        }

        ScriptValue Int(int64_t value) {
            return ScriptValue(std::in_place_type<int64_t>, value);
        }

        ScriptValue Number(double value) {
            return ScriptValue(std::in_place_type<double>, value);
        }

        ScriptValue Text(StringView value) {
            return ScriptValue(std::in_place_type<StringView>, value);
        }

        Vector<uint8_t> Bytes(const ScriptBox& box) {
            BinarySerializer serializer;
            if (serializer.BeginObject("box")) {
                box.Serialize(serializer);
                serializer.EndObject();
            }
            return serializer.GetData();
        }

        void Fill(ScriptBox& box) {
            box.numbers = {1, 2, 3};
            box.items.resize(2);
            box.items[0].id = 10;
            box.items[1].id = 11;
        }

        /// A box a script follows: gone once `box` is cleared; counts what the host told it and keeps the last name
        class FollowedBox final : public IScriptObject {
        public:
            explicit FollowedBox(ScriptBox& given) : box(&given) {}

            TypedRef Resolve() override {
                return box != nullptr ? TypedRef::Of(*box) : TypedRef{};
            }

            void OnWritten(StringView field) override {
                ++writes;
                if (onWritten) {
                    onWritten();
                }
                // After the hook ran: the name has to outlive what the hook did to the host
                last.assign(field.data(), field.size());
            }

            ScriptBox* box;
            int32_t writes = 0;
            FixedString<64, true> last;
            MoveOnlyFunction<void()> onWritten;
        };

        StringView LastWritten(const FollowedBox& followed) {
            return StringView(followed.last.data(), followed.last.size());
        }

        class ScriptHostTest : public ::testing::Test {
        protected:
            ScriptHostTest() {
                Fill(_box);
                _roots.Register("box", ControlRoot{[this] { return _shown != nullptr ? TypedRef::Of(*_shown) : TypedRef{}; }, false});
            }

            ScriptHandle Box() {
                return HandleOf(_host.Root("box"));
            }

            ScriptBox _box;
            ScriptBox* _shown = &_box;
            ControlRoots _roots;
            ScriptHost _host{_roots};
        };

        class ScriptColorHostTest : public ::testing::Test {
        protected:
            static constexpr Color kPrimary{200, 100, 50, 255};

            ScriptColorHostTest() {
                CoreManager::GetUIThemes().Clear();
                CoreManager::GetUIThemes().Set("light"_intern, "primary", kPrimary);
                _palette.swatches.resize(1);
                _palette.swatches[0].color = UIColor::FromToken("primary"_intern);
            }

            ~ScriptColorHostTest() override {
                CoreManager::GetUIThemes().Clear();
            }

            ScriptColor ColorAt(ScriptHandle handle, StringView path) {
                return Held<ScriptColor>(_host.Get(handle, path));
            }

            ScriptPalette _palette;
            ControlRoots _roots;
            ScriptHost _host{_roots};
        };

    }  // namespace

    TEST_F(ScriptColorHostTest, AUiColourIsReadWholeWithItsTokenAtAFixedAndAListPath) {
        const ScriptHandle palette = HandleOf(_host.Attach(TypedRef::Of(_palette)));

        const ScriptColor literal = ColorAt(palette, "fill");
        EXPECT_TRUE(ColorsEqual(literal.color, Color{10, 20, 30, 40}));
        EXPECT_EQ(literal.token, "");

        // Never drawn, so the field holds no channels yet: the read asks the theme
        const ScriptColor token = ColorAt(palette, "swatches[0].color");
        EXPECT_TRUE(ColorsEqual(token.color, kPrimary));
        EXPECT_EQ(token.token, "primary");
        EXPECT_EQ(Held<uint64_t>(_host.Get(palette, "fill.r")), 10u);
        EXPECT_EQ(CodeOf(_host.Get(palette, "swatches[0]")), "not_a_value");
        EXPECT_EQ(CodeOf(_host.Get(palette, "plain.nope")), "not_found");
    }

    TEST_F(ScriptColorHostTest, AUiColourIsWrittenByEveryTextAndWholeAndATokenSurvivesTheRoundTrip) {
        const ScriptHandle palette = HandleOf(_host.Attach(TypedRef::Of(_palette)));
        UIColor& swatch = _palette.swatches[0].color;

        for (const StringView path : {StringView("fill"), StringView("swatches[0].color")}) {
            const UIColor& field = path == "fill" ? _palette.fill : swatch;
            EXPECT_EQ(CodeOf(_host.Set(palette, path, Text("#010203"))), "ok");
            EXPECT_TRUE(field == UIColor(Color{1, 2, 3, 255}));
            EXPECT_EQ(CodeOf(_host.Set(palette, path, Text("4,5,6,7"))), "ok");
            EXPECT_TRUE(field == UIColor(Color{4, 5, 6, 7}));
            EXPECT_EQ(CodeOf(_host.Set(palette, path, Text("@primary"))), "ok");
            EXPECT_EQ(field.token, "primary"_intern);
            EXPECT_TRUE(ColorsEqual(field, kPrimary)) << "resolved by the write, no draw needed";
            EXPECT_EQ(CodeOf(_host.Set(palette, path, ScriptValue(ScriptColor{Color{8, 9, 10, 11}, {}}))), "ok");
            EXPECT_TRUE(field == UIColor(Color{8, 9, 10, 11}));
        }

        swatch = UIColor::FromToken("primary"_intern);
        const auto read = _host.Get(palette, "swatches[0].color");
        ASSERT_TRUE(read.has_value());
        EXPECT_EQ(CodeOf(_host.Set(palette, "fill", *read)), "ok");
        EXPECT_EQ(_palette.fill.token, "primary"_intern);
    }

    TEST_F(ScriptColorHostTest, ARefusedColourWriteChangesNothing) {
        const ScriptHandle palette = HandleOf(_host.Attach(TypedRef::Of(_palette), true));
        const UIColor fill = _palette.fill;
        const UIColor swatch = _palette.swatches[0].color;

        for (const StringView path : {StringView("fill"), StringView("swatches[0].color")}) {
            for (const StringView bad : {StringView("blue"), StringView("@"), StringView("@1st"), StringView("")}) {
                EXPECT_EQ(CodeOf(_host.Set(palette, path, Text(bad))), "out_of_range") << String(bad).c_str();
            }
            EXPECT_EQ(CodeOf(_host.Set(palette, path, ScriptValue(ScriptColor{Color{}, "no name"}))), "out_of_range");
            EXPECT_EQ(CodeOf(_host.Set(palette, path, Int(1))), "type_mismatch");
            EXPECT_EQ(CodeOf(_host.Set(palette, path, ScriptValue{})), "unsupported_type");
        }
        EXPECT_TRUE(_palette.fill == fill);
        EXPECT_TRUE(_palette.swatches[0].color == swatch);

        const ScriptValue whole(ScriptColor{Color{1, 2, 3, 4}, {}});
        EXPECT_EQ(CodeOf(_host.Set(palette, "sealed", Text("#000000"))), "read_only");
        EXPECT_EQ(CodeOf(_host.Set(palette, "sealed", whole)), "read_only");
        EXPECT_EQ(CodeOf(_host.Set(palette, "plain", Text("#000000"))), "not_a_value");
        EXPECT_EQ(CodeOf(_host.Set(palette, "plain", whole)), "not_a_value");
        EXPECT_EQ(CodeOf(_host.Set(palette, "fill.r", whole)), "type_mismatch");
        EXPECT_EQ(CodeOf(_host.Set(palette, "swatches[3].color", whole)), "not_found");

        // Read-only below a list element: only the walk to the value itself sees it
        const UIColor frame = _palette.swatches[0].frame;
        EXPECT_EQ(CodeOf(_host.Set(palette, "swatches[0].frame", Text("#000000"))), "read_only");
        EXPECT_EQ(CodeOf(_host.Set(palette, "swatches[0].frame", whole)), "read_only");
        EXPECT_TRUE(_palette.swatches[0].frame == frame);
    }

    TEST_F(ScriptColorHostTest, ASteadyReadAndWriteOfAColourBehindAListAllocateNothing) {
        const ScriptHandle palette = HandleOf(_host.Attach(TypedRef::Of(_palette)));
        const auto type = _host.TypeOf(palette);
        ASSERT_TRUE(type.has_value());
        const auto id = _host.ResolveProperty(**type, "swatches[0].color");
        ASSERT_TRUE(id.has_value());

        const auto frame = [&] {
            bool ok = true;
            ok &= _host.Get(palette, "swatches[0].color").has_value();
            ok &= _host.Get(palette, *id).has_value();
            ok &= _host.Set(palette, "swatches[0].color", Text("@primary")).has_value();
            ok &= _host.Set(palette, *id, Text("#010203")).has_value();
            ok &= _host.Set(palette, "swatches[0].color", ScriptValue(ScriptColor{Color{}, "primary"})).has_value();
            ok &= _host.Set(palette, *id, ScriptValue(ScriptColor{Color{1, 2, 3, 4}, {}})).has_value();
            EXPECT_TRUE(ok);
        };
        frame();
        ExpectNoAllocations(frame);
        EXPECT_TRUE(_palette.swatches[0].color == UIColor(Color{1, 2, 3, 4}));
    }

    TEST_F(ScriptColorHostTest, AReadOnlyColourBehindAListIsStillRefusedOnceItWasRead) {
        const ScriptHandle palette = HandleOf(_host.Attach(TypedRef::Of(_palette)));
        const UIColor frame = _palette.swatches[0].frame;
        ASSERT_TRUE(_host.Get(palette, "swatches[0].frame").has_value());

        EXPECT_EQ(CodeOf(_host.Set(palette, "swatches[0].frame", Text("#000000"))), "read_only");
        EXPECT_EQ(CodeOf(_host.Set(palette, "swatches[0].frame", ScriptValue(ScriptColor{Color{1, 2, 3, 4}, {}}))), "read_only");
        EXPECT_TRUE(_palette.swatches[0].frame == frame);
    }

    TEST_F(ScriptColorHostTest, ANewTokenNameIsInternedOnlyWhereInterningIsAllowedAndWithinTheBudget) {
        const ScriptHandle closed = HandleOf(_host.Attach(TypedRef::Of(_palette)));
        const String fresh = FreshText("script_token");
        const String reference = Format("@{}", fresh);

        for (const StringView path : {StringView("fill"), StringView("swatches[0].color")}) {
            EXPECT_EQ(CodeOf(_host.Set(closed, path, Text(reference))), "interning");
            EXPECT_EQ(CodeOf(_host.Set(closed, path, ScriptValue(ScriptColor{Color{}, fresh}))), "interning");
            // A name the pool holds costs nothing, so it needs no permission
            EXPECT_EQ(CodeOf(_host.Set(closed, path, Text("@primary"))), "ok");
        }

        const ScriptHandle open = HandleOf(_host.Attach(TypedRef::Of(_palette), true));
        _host.SetInternBytes(0);
        EXPECT_EQ(CodeOf(_host.Set(open, "fill", Text(reference))), "limit_exceeded");
        EXPECT_EQ(CodeOf(_host.Set(open, "swatches[0].color", Text(reference))), "limit_exceeded");
        EXPECT_FALSE(PoolString::Find(StringView(fresh.data(), fresh.size())).has_value());
        EXPECT_EQ(_palette.fill.token, "primary"_intern);
    }

    TEST(ScriptStatusTest, EveryPropertyErrorAndCallStatusHasItsName) {
        for (const StringView name : EnumUtils<PropertyErrorCode>::Names()) {
            EXPECT_TRUE(EnumUtils<ScriptStatus>::Cast(name).has_value()) << String(name).c_str();
        }
        for (const StringView name : EnumUtils<CallStatus>::Names()) {
            EXPECT_TRUE(EnumUtils<ScriptStatus>::Cast(name).has_value()) << String(name).c_str();
        }
    }

    TEST_F(ScriptHostTest, ReadsEveryScalarAndText) {
        const ScriptHandle box = Box();
        EXPECT_FALSE(Held<bool>(_host.Get(box, "flag")));
        EXPECT_EQ(Held<int64_t>(_host.Get(box, "i8")), -8);
        EXPECT_EQ(Held<int64_t>(_host.Get(box, "i16")), -16);
        EXPECT_EQ(Held<int64_t>(_host.Get(box, "i32")), -32);
        EXPECT_EQ(Held<int64_t>(_host.Get(box, "i64")), -64);
        EXPECT_EQ(Held<uint64_t>(_host.Get(box, "u8")), 8U);
        EXPECT_EQ(Held<uint64_t>(_host.Get(box, "u16")), 16U);
        EXPECT_EQ(Held<uint64_t>(_host.Get(box, "u32")), 32U);
        EXPECT_EQ(Held<uint64_t>(_host.Get(box, "u64")), 64U);
        EXPECT_DOUBLE_EQ(Held<double>(_host.Get(box, "ratio")), 0.25);
        EXPECT_DOUBLE_EQ(Held<double>(_host.Get(box, "wide")), 0.125);
        EXPECT_EQ(Held<StringView>(_host.Get(box, "mode")), "Walk");
        EXPECT_EQ(Held<StringView>(_host.Get(box, "text")), "text");
        _box.tag = "tag";
        EXPECT_EQ(Held<StringView>(_host.Get(box, "tag")), "tag");
        _box.name = "a name of the pool"_intern;
        EXPECT_EQ(Held<StringView>(_host.Get(box, "name")), "a name of the pool");
        EXPECT_EQ(Held<int64_t>(_host.Get(box, "numbers[2]")), 3);
        EXPECT_EQ(Held<int64_t>(_host.Get(box, "items[1].id")), 11);
        _box.maybe = 5;
        EXPECT_EQ(Held<int64_t>(_host.Get(box, "maybe")), 5);
        EXPECT_EQ(Held<int64_t>(_host.Get(box, "secret")), 8) << "a hidden field is read";
    }

    TEST_F(ScriptHostTest, ReadsAndWritesEveryMathTypeWhole) {
        const ScriptHandle box = Box();
        const auto roundTrip = [&](StringView path, const ScriptValue& value) {
            const auto written = _host.Set(box, path, value);
            EXPECT_TRUE(written.has_value()) << String(path).c_str() << ": " << (written.has_value() ? "" : written.error().message.c_str());
        };
        roundTrip("planar", ScriptValue(Vec2{1.0f, 2.0f}));
        roundTrip("spatial", ScriptValue(Vec3{3.0f, 4.0f, 5.0f}));
        roundTrip("weights", ScriptValue(Vec4{6.0f, 7.0f, 8.0f, 9.0f}));
        roundTrip("cell", ScriptValue(IVec2{-1, 2}));
        roundTrip("turn", ScriptValue(Quat{0.5f, 0.5f, 0.5f, 0.5f}));
        roundTrip("area", ScriptValue(Rect{1.0f, 2.0f, 3.0f, 4.0f}));
        roundTrip("tint", ScriptValue(Color{1, 2, 3, 4}));

        EXPECT_EQ(Held<Vec2>(_host.Get(box, "planar")), (Vec2{1.0f, 2.0f}));
        EXPECT_EQ(Held<Vec3>(_host.Get(box, "spatial")), (Vec3{3.0f, 4.0f, 5.0f}));
        EXPECT_EQ(Held<Vec4>(_host.Get(box, "weights")), (Vec4{6.0f, 7.0f, 8.0f, 9.0f}));
        EXPECT_EQ(Held<IVec2>(_host.Get(box, "cell")), (IVec2{-1, 2}));
        EXPECT_EQ(Held<Quat>(_host.Get(box, "turn")), (Quat{0.5f, 0.5f, 0.5f, 0.5f}));
        EXPECT_FLOAT_EQ(Held<Rect>(_host.Get(box, "area")).h, 4.0f);
        EXPECT_EQ(Held<Color>(_host.Get(box, "tint")).a, 4);
        EXPECT_EQ(_box.cell, (IVec2{-1, 2}));

        // A member of a math value has no fixed part: the path forms reach it, an id does not
        EXPECT_DOUBLE_EQ(Held<double>(_host.Get(box, "spatial.y")), 4.0);
        EXPECT_TRUE(_host.Set(box, "spatial.y", Number(40.0)).has_value());
        EXPECT_FLOAT_EQ(_box.spatial.y, 40.0f);
        const auto type = _host.TypeOf(box);
        ASSERT_TRUE(type.has_value());
        EXPECT_EQ(CodeOf(_host.ResolveProperty(**type, "spatial.y")), "not_found");
    }

    TEST_F(ScriptHostTest, ARefusedMathWriteChangesNothing) {
        const ScriptHandle box = Box();
        const float nan = std::numeric_limits<float>::quiet_NaN();
        EXPECT_EQ(CodeOf(_host.Set(box, "planar", ScriptValue(Vec2{1.0f, nan}))), "out_of_range");
        EXPECT_EQ(CodeOf(_host.Set(box, "bounded", ScriptValue(Vec2{5.0f, 11.0f}))), "out_of_range");
        EXPECT_EQ(CodeOf(_host.Set(box, "planar", ScriptValue(Vec3{1.0f, 2.0f, 3.0f}))), "type_mismatch");
        EXPECT_EQ(CodeOf(_host.Set(box, "i32", ScriptValue(Vec2{1.0f, 2.0f}))), "type_mismatch");
        EXPECT_EQ(CodeOf(_host.Set(box, "planar.x", ScriptValue(Vec2{1.0f, 2.0f}))), "type_mismatch");
        EXPECT_EQ(CodeOf(_host.Set(box, "maybeSpot", ScriptValue(Vec3{1.0f, 2.0f, 3.0f}))), "not_found") << "the optional is empty";
        EXPECT_EQ(CodeOf(_host.Set(box, "anchor", ScriptValue(Vec2{1.0f, 2.0f}))), "read_only");
        EXPECT_EQ(CodeOf(_host.Set(box, "planar", Number(1.0))), "not_a_value");
        EXPECT_EQ(CodeOf(_host.Set(box, "planar", ScriptValue{})), "unsupported_type");
        EXPECT_EQ(CodeOf(_host.Set(box, "planar", ScriptValue(box))), "unsupported_type");
        EXPECT_EQ(Bytes(_box), Bytes([] {
                      ScriptBox fresh;
                      Fill(fresh);
                      return fresh;
                  }()));
    }

    TEST_F(ScriptHostTest, ReadsAndWritesTheDoubleMathTypesInFullPrecision) {
        const ScriptHandle box = Box();
        constexpr double fine = 0.1 + 1e-12;  // no float holds it
        constexpr double huge = 1e300;
        const auto roundTrip = [&]<typename T>(StringView path, const T& value) {
            const auto written = _host.Set(box, path, ScriptValue(value));
            EXPECT_TRUE(written.has_value()) << String(path).c_str() << ": " << (written.has_value() ? "" : written.error().message.c_str());
            EXPECT_EQ(Held<T>(_host.Get(box, path)), value) << String(path).c_str();
        };
        roundTrip("planarDouble", Vec2d{fine, huge});
        roundTrip("spatialDouble", Vec3d{fine, huge, -fine});
        roundTrip("weightsDouble", Vec4d{fine, huge, -huge, -fine});
        roundTrip("turnDouble", Quatd{fine, -fine, huge, -huge});
        EXPECT_EQ(_box.spatialDouble, (Vec3d{fine, huge, -fine}));

        EXPECT_EQ(Held<double>(_host.Get(box, "spatialDouble.y")), huge);
        EXPECT_TRUE(_host.Set(box, "spatialDouble.y", Number(fine)).has_value());
        EXPECT_EQ(_box.spatialDouble.y, fine);
        const auto type = _host.TypeOf(box);
        ASSERT_TRUE(type.has_value());
        EXPECT_EQ(CodeOf(_host.ResolveProperty(**type, "spatialDouble.y")), "not_found");
    }

    TEST_F(ScriptHostTest, ARefusedDoubleMathWriteChangesNothing) {
        const ScriptHandle box = Box();
        const double nan = std::numeric_limits<double>::quiet_NaN();
        const double infinity = std::numeric_limits<double>::infinity();
        EXPECT_EQ(CodeOf(_host.Set(box, "planarDouble", ScriptValue(Vec2d{1.0, nan}))), "out_of_range");
        EXPECT_EQ(CodeOf(_host.Set(box, "spatialDouble", ScriptValue(Vec3d{infinity, 0.0, 0.0}))), "out_of_range");
        EXPECT_EQ(CodeOf(_host.Set(box, "weightsDouble", ScriptValue(Vec4d{0.0, 0.0, 0.0, nan}))), "out_of_range");
        EXPECT_EQ(CodeOf(_host.Set(box, "turnDouble", ScriptValue(Quatd{0.0, -infinity, 0.0, 1.0}))), "out_of_range");
        EXPECT_EQ(CodeOf(_host.Set(box, "boundedDouble", ScriptValue(Vec3d{5.0, 5.0, 10.0 + 1e-12}))), "out_of_range");
        EXPECT_EQ(CodeOf(_host.Set(box, "spatialDouble", ScriptValue(Vec3{1.0f, 2.0f, 3.0f}))), "type_mismatch");
        EXPECT_EQ(CodeOf(_host.Set(box, "spatial", ScriptValue(Vec3d{1.0, 2.0, 3.0}))), "type_mismatch");
        EXPECT_EQ(Bytes(_box), Bytes([] {
                      ScriptBox fresh;
                      Fill(fresh);
                      return fresh;
                  }()));
    }

    TEST_F(ScriptHostTest, AWriteGivesTheCodeAndTheStateOfSetProperty) {
        struct Case {
            StringView path;
            PropertyValue value;
        };
        const auto boolean = [](bool value) { return PropertyValue(std::in_place_type<bool>, value); };
        const auto integer = [](int64_t value) { return PropertyValue(std::in_place_type<int64_t>, value); };
        const auto natural = [](uint64_t value) { return PropertyValue(std::in_place_type<uint64_t>, value); };
        const auto number = [](double value) { return PropertyValue(std::in_place_type<double>, value); };
        const auto text = [](StringView value) { return PropertyValue(std::in_place_type<String>, String(value.data(), value.size())); };

        const Vector<Case> cases = {
            {"flag", boolean(true)},
            {"flag", integer(1)},
            {"i8", integer(127)},
            {"i8", integer(128)},
            {"i8", integer(-129)},
            {"i16", integer(40000)},
            {"i32", number(1.0)},
            {"i32", natural(5)},
            {"i64", integer(std::numeric_limits<int64_t>::min())},
            {"i64", natural(std::numeric_limits<uint64_t>::max())},
            {"u8", integer(-1)},
            {"u8", integer(200)},
            {"u16", integer(70000)},
            {"u32", integer(1)},
            {"u64", natural(std::numeric_limits<uint64_t>::max())},
            {"ratio", integer(2)},
            {"ratio", number(1e39)},
            {"ratio", number(std::numeric_limits<double>::quiet_NaN())},
            {"ratio", text("1")},
            {"wide", number(1e300)},
            {"wide", boolean(true)},
            {"health", integer(100)},
            {"health", integer(101)},
            {"health", integer(-1)},
            {"mode", text("Run")},
            {"mode", text("Nope")},
            {"mode", integer(0)},
            {"mode", integer(7)},
            {"text", text("hello")},
            {"text", integer(5)},
            {"tag", text("short")},
            {"tag", text("much too long a text")},
            {"name", text("not for the pool")},
            {"maybe", integer(3)},
            {"numbers[1]", integer(20)},
            {"numbers[9]", integer(20)},
            {"numbers", integer(1)},
            {"items[0].id", integer(4)},
            {"items[0]", integer(4)},
            {"node", integer(1)},
            {"node.level", integer(7)},
            {"node.leaf.value", integer(3)},
            {"node.leaf.ratio", number(11.0)},
            {"node.leaf.serial", integer(1)},
            {"node.leaf.label", text("renamed")},
            {"planar.x", number(2.0)},
            {"bounded.x", number(11.0)},
            {"anchor.x", number(1.0)},
            {"frozen.level", integer(1)},
            {"frozen.leaf.value", integer(1)},
            {"frozen.leaf.spot.x", number(1.0)},
            {"buried.level", integer(1)},
            {"locked", integer(1)},
            {"secret", integer(1)},
            {"nope", integer(1)},
            {"node.nope", integer(1)},
            {"i32.x", integer(1)},
            {"a..b", integer(1)},
            {"", integer(1)},
        };

        ScriptBox reference;
        Fill(reference);
        const ScriptHandle box = Box();
        for (const Case& entry : cases) {
            const ScriptValue value = std::visit(
                [](const auto& given) -> ScriptValue {
                    using T = std::remove_cvref_t<decltype(given)>;
                    if constexpr (std::is_same_v<T, String>) {
                        return ScriptValue(std::in_place_type<StringView>, given.data(), given.size());
                    } else {
                        return ScriptValue(std::in_place_type<T>, given);
                    }
                },
                entry.value);
            const auto expected = SetProperty(TypedRef::Of(reference), entry.path, entry.value);
            const StringView expectedCode = expected.has_value() ? StringView("ok") : EnumUtils<PropertyErrorCode>::ToString(expected.error().code);
            EXPECT_EQ(CodeOf(_host.Set(box, entry.path, value)), expectedCode) << String(entry.path).c_str();
            ASSERT_EQ(Bytes(_box), Bytes(reference)) << String(entry.path).c_str();
        }
    }

    TEST_F(ScriptHostTest, AnIdReadsAndWritesAsItsPathDoes) {
        const ScriptHandle box = Box();
        const auto type = _host.TypeOf(box);
        ASSERT_TRUE(type.has_value());
        const auto leafValue = _host.ResolveProperty(**type, "node.leaf.value");
        ASSERT_TRUE(leafValue.has_value());
        EXPECT_EQ(*_host.ResolveProperty(**type, "node.leaf.value"), *leafValue) << "one id per type and path";
        EXPECT_TRUE(_host.Set(box, *leafValue, Int(33)).has_value());
        EXPECT_EQ(_box.node.leaf.value, 33);
        EXPECT_EQ(Held<int64_t>(_host.Get(box, *leafValue)), 33);

        const auto element = _host.ResolveProperty(**type, "numbers[0]");
        ASSERT_TRUE(element.has_value());
        EXPECT_TRUE(_host.Set(box, *element, Int(100)).has_value());
        EXPECT_EQ(_box.numbers[0], 100);
        EXPECT_EQ(Held<int64_t>(_host.Get(box, *element)), 100);

        const auto frozen = _host.ResolveProperty(**type, "frozen.level");
        ASSERT_TRUE(frozen.has_value());
        EXPECT_EQ(CodeOf(_host.Set(box, *frozen, Int(1))), "read_only");
        const auto object = _host.ResolveProperty(**type, "node");
        ASSERT_TRUE(object.has_value());
        EXPECT_EQ(Held<ScriptHandle>(_host.Get(box, *object)), HandleOf(_host.Child(box, "node")));

        EXPECT_EQ(CodeOf(_host.Get(box, ScriptPropertyId{100000})), "not_found");
    }

    TEST_F(ScriptHostTest, AnIdOfAnotherTypeIsRefusedAndOneOfABaseReadsADerivedObject) {
        ScriptLeaf leaf;
        ScriptDerived derived;
        const ScriptHandle leafHandle = HandleOf(_host.Attach(TypedRef::Of(leaf)));
        const ScriptHandle derivedHandle = HandleOf(_host.Attach(TypedRef::Of(derived)));
        const TypeInfo& leafType = Require(TypeRegistry::GetInstance().Find("ScriptLeaf"));
        const auto value = _host.ResolveProperty(leafType, "value");
        ASSERT_TRUE(value.has_value());

        derived.value = 12;
        EXPECT_EQ(Held<int64_t>(_host.Get(derivedHandle, *value)), 12);
        EXPECT_EQ(CodeOf(_host.Get(Box(), *value)), "type_mismatch");
        EXPECT_EQ(CodeOf(_host.Set(Box(), *value, Int(1))), "type_mismatch");
        EXPECT_EQ(Held<int64_t>(_host.Get(leafHandle, *value)), 1);
    }

    TEST_F(ScriptHostTest, TheNewTextsItInternsAreLimited) {
        // Room for one of the new texts below, not for two
        ScriptHost host{_roots, TypeRegistry::GetInstance(), 64};
        const ScriptHandle box = HandleOf(host.Attach(TypedRef::Of(_box), true));
        ScriptTool tool;
        const ScriptHandle method = HandleOf(host.Attach(TypedRef::Of(tool), true));
        const String taken = FreshText("script host budget, the first");
        const String over = FreshText("script host budget, the second");
        const ScriptValue known{StringView(taken)};
        const ScriptValue refused{StringView(over)};
        EXPECT_TRUE(host.Set(box, "name", known).has_value());

        EXPECT_EQ(CodeOf(host.Set(box, "name", refused)), "limit_exceeded");
        EXPECT_EQ(CodeOf(host.Call(method, "Name", Span<const ScriptValue>(&refused, 1))), "limit_exceeded");
        EXPECT_EQ(tool.calls, 0);
        EXPECT_EQ(_box.name.ToStringView(), StringView(taken));
        EXPECT_FALSE(PoolString::Find(StringView(over)).has_value());

        // What the pool has already, and what no pool gets, cost nothing
        EXPECT_TRUE(host.Set(box, "name", known).has_value());
        EXPECT_TRUE(host.Set(box, "text", refused).has_value());

        // By id, as `obj.name = text` of a script writes
        const auto type = host.TypeOf(box);
        ASSERT_TRUE(type.has_value());
        const auto name = host.ResolveProperty(**type, "name");
        ASSERT_TRUE(name.has_value());
        EXPECT_EQ(CodeOf(host.Set(box, *name, refused)), "limit_exceeded");
        EXPECT_EQ(_box.name.ToStringView(), StringView(taken));
        EXPECT_FALSE(PoolString::Find(StringView(over)).has_value());
        EXPECT_TRUE(host.Set(box, *name, known).has_value());
    }

    TEST_F(ScriptHostTest, ThePropertiesItKeepsAreLimited) {
        const ScriptHandle box = Box();
        const TypeInfo& type = Require(TypeRegistry::GetInstance().Find("ScriptBox"));
        for (size_t i = 0; i < ScriptHost::kMaxCachedProperties; ++i) {
            ASSERT_TRUE(_host.ResolveProperty(type, Format("numbers[{}]", i)).has_value()) << i;
        }
        EXPECT_EQ(CodeOf(_host.ResolveProperty(type, "i32")), "too_many_paths");
        EXPECT_TRUE(_host.ResolveProperty(type, "numbers[0]").has_value()) << "a kept one is still given";

        // The path forms go on without the cache
        EXPECT_EQ(Held<int64_t>(_host.Get(box, "i32")), -32);
        EXPECT_TRUE(_host.Set(box, "node.leaf.value", Int(5)).has_value());
        EXPECT_EQ(_box.node.leaf.value, 5);
        EXPECT_EQ(Held<ScriptHandle>(_host.Get(box, "node")), HandleOf(_host.Child(box, "node")));
    }

    TEST_F(ScriptHostTest, AChildIsTheObjectHeldByValueAndCarriesWhatTheWayToItSays) {
        const ScriptHandle box = Box();
        const ScriptHandle node = HandleOf(_host.Child(box, "node"));
        EXPECT_EQ(HandleOf(_host.Child(box, "node")), node);
        EXPECT_EQ(Held<ScriptHandle>(_host.Get(box, "node")), node);
        EXPECT_EQ(HandleOf(_host.Child(box, "")), box);
        const ScriptHandle leaf = HandleOf(_host.Child(node, "leaf"));
        EXPECT_TRUE(_host.Set(leaf, "value", Int(21)).has_value());
        EXPECT_EQ(_box.node.leaf.value, 21);

        const ScriptHandle frozen = HandleOf(_host.Child(box, "frozen"));
        const ScriptHandle frozenLeaf = HandleOf(_host.Child(frozen, "leaf"));
        const ScriptHandle deep = HandleOf(_host.Child(box, "frozen.leaf"));
        const ScriptHandle buried = HandleOf(_host.Child(box, "buried.leaf"));
        for (const ScriptHandle handle : {frozenLeaf, deep}) {
            EXPECT_EQ(CodeOf(_host.Set(handle, "value", Int(2))), "read_only");
            EXPECT_EQ(CodeOf(_host.Set(handle, "spot", ScriptValue(Vec3{1.0f, 1.0f, 1.0f}))), "read_only");
            EXPECT_EQ(CodeOf(_host.Set(handle, "spot.x", Number(1.0))), "read_only");
            EXPECT_EQ(Held<int64_t>(_host.Get(handle, "value")), 1);
        }
        EXPECT_EQ(CodeOf(_host.Set(buried, "value", Int(2))), "hidden");
        EXPECT_EQ(CodeOf(_host.Set(buried, "spot.x", Number(1.0))), "hidden");
        EXPECT_EQ(_box.frozen.leaf.value, 1);
        EXPECT_EQ(_box.buried.leaf.value, 1);

        EXPECT_EQ(CodeOf(_host.Child(box, "i32")), "type_mismatch");
        EXPECT_EQ(CodeOf(_host.Child(box, "numbers")), "not_found");
        EXPECT_EQ(CodeOf(_host.Child(box, "nope")), "not_found");
        EXPECT_EQ(CodeOf(_host.Get(box, "numbers")), "not_a_value");
        EXPECT_EQ(CodeOf(_host.Get(box, "items[0]")), "not_a_value");
    }

    TEST_F(ScriptHostTest, AConstObjectIsOnlyRead) {
        const ScriptBox constant;
        const ScriptHandle box = HandleOf(_host.Attach(TypedRef::Of(constant)));
        const ScriptHandle node = HandleOf(_host.Child(box, "node"));
        EXPECT_EQ(Held<int64_t>(_host.Get(node, "level")), 2);
        EXPECT_EQ(CodeOf(_host.Set(box, "i32", Int(1))), "read_only");
        EXPECT_EQ(CodeOf(_host.Set(box, "planar", ScriptValue(Vec2{1.0f, 1.0f}))), "read_only");
        EXPECT_EQ(CodeOf(_host.Set(box, "planar.x", Number(1.0))), "read_only");
        EXPECT_EQ(CodeOf(_host.Set(node, "level", Int(1))), "read_only");
        EXPECT_EQ(constant.node.level, 2);
    }

    TEST_F(ScriptHostTest, APoolStringIsWrittenOnlyWhereInterningIsAllowed) {
        EXPECT_EQ(CodeOf(_host.Set(Box(), "name", Text("a script's name"))), "interning");
        const ScriptHandle allowed = HandleOf(_host.Attach(TypedRef::Of(_box), true));
        EXPECT_TRUE(_host.Set(allowed, "name", Text("a script's name")).has_value());
        EXPECT_EQ(_box.name.ToStringView(), "a script's name");

        _roots.Register("open", ControlRoot{[this] { return TypedRef::Of(_box); }, true});
        const ScriptHandle open = HandleOf(_host.Root("open"));
        EXPECT_TRUE(_host.Set(open, "name", Text("another name of a script")).has_value());
        EXPECT_EQ(_box.name.ToStringView(), "another name of a script");
    }

    TEST_F(ScriptHostTest, ADetachedHandleAndItsChildrenAreStale) {
        ScriptBox owned;
        const ScriptHandle first = HandleOf(_host.Attach(TypedRef::Of(owned)));
        const ScriptHandle node = HandleOf(_host.Child(first, "node"));
        const ScriptHandle leaf = HandleOf(_host.Child(node, "leaf"));
        EXPECT_TRUE(_host.Detach(first).has_value());
        for (const ScriptHandle handle : {first, node, leaf}) {
            EXPECT_EQ(CodeOf(_host.Get(handle, "level")), "stale_handle");
            EXPECT_EQ(CodeOf(_host.Set(handle, "level", Int(1))), "stale_handle");
            EXPECT_EQ(CodeOf(_host.Child(handle, "leaf")), "stale_handle");
            EXPECT_EQ(CodeOf(_host.TypeOf(handle)), "stale_handle");
        }
        EXPECT_EQ(CodeOf(_host.Detach(first)), "stale_handle");
        EXPECT_EQ(CodeOf(_host.Get(ScriptHandle{}, "level")), "stale_handle");
        EXPECT_EQ(CodeOf(_host.Get(ScriptHandle{1000, 1}, "level")), "stale_handle");

        // The slots are taken again under new numbers: what was stale stays stale
        const ScriptHandle second = HandleOf(_host.Attach(TypedRef::Of(owned)));
        const ScriptHandle secondNode = HandleOf(_host.Child(second, "node"));
        EXPECT_NE(second, first);
        EXPECT_NE(secondNode, node);
        EXPECT_EQ(CodeOf(_host.TypeOf(first)), "stale_handle");
        EXPECT_EQ(CodeOf(_host.TypeOf(node)), "stale_handle");
        EXPECT_EQ(Held<int64_t>(_host.Get(secondNode, "level")), 2);

        // A child alone ends without its parent
        EXPECT_TRUE(_host.Detach(secondNode).has_value());
        EXPECT_EQ(CodeOf(_host.TypeOf(secondNode)), "stale_handle");
        EXPECT_EQ(Held<int64_t>(_host.Get(HandleOf(_host.Child(second, "node")), "level")), 2);
        EXPECT_EQ(CodeOf(_host.Attach(TypedRef{})), "no_object");
    }

    TEST_F(ScriptHostTest, AFollowedObjectIsStaleOnceItIsGone) {
        const auto followed = New<FollowedBox>(_box);
        const ScriptHandle box = HandleOf(_host.Follow(followed));
        const ScriptHandle node = HandleOf(_host.Child(box, "node"));
        const TypeInfo& type = Require(TypeRegistry::GetInstance().Find("ScriptBox"));
        const auto id = _host.ResolveProperty(type, "i32");
        ASSERT_TRUE(id.has_value());

        followed->box = nullptr;
        for (const ScriptHandle handle : {box, node}) {
            EXPECT_EQ(CodeOf(_host.Get(handle, "level")), "stale_handle");
            EXPECT_EQ(CodeOf(_host.Get(handle, *id)), "stale_handle");
            EXPECT_EQ(CodeOf(_host.Set(handle, "level", Int(1))), "stale_handle");
            EXPECT_EQ(CodeOf(_host.Set(handle, *id, Int(1))), "stale_handle");
            EXPECT_EQ(CodeOf(_host.Child(handle, "leaf")), "stale_handle");
            EXPECT_EQ(CodeOf(_host.TypeOf(handle)), "stale_handle");
            EXPECT_EQ(CodeOf(_host.Call(handle, "Touch", {})), "stale_handle");
        }
        EXPECT_EQ(followed->writes, 0);
        EXPECT_EQ(CodeOf(_host.Follow(followed)), "no_object");
        EXPECT_EQ(CodeOf(_host.Follow({})), "no_object");
        EXPECT_TRUE(_host.Detach(box).has_value());
    }

    TEST_F(ScriptHostTest, AWriteThroughAFollowedHandleNamesTheObjectsOwnField) {
        const auto followed = New<FollowedBox>(_box);
        const ScriptHandle box = HandleOf(_host.Follow(followed));
        const ScriptHandle node = HandleOf(_host.Child(box, "node"));
        const ScriptHandle leaf = HandleOf(_host.Child(node, "leaf"));
        const ScriptHandle deep = HandleOf(_host.Child(box, "node.leaf"));
        const TypeInfo& type = Require(TypeRegistry::GetInstance().Find("ScriptBox"));
        const auto id = _host.ResolveProperty(type, "node.leaf.value");
        ASSERT_TRUE(id.has_value());

        int32_t accepted = 0;
        // The write is an argument, done before the body runs: the writes are counted here
        const auto told = [&](const std::expected<void, ScriptError>& written, StringView field) {
            EXPECT_EQ(CodeOf(written), "ok") << String(field).c_str();
            EXPECT_EQ(followed->writes, ++accepted) << String(field).c_str();
            EXPECT_EQ(LastWritten(*followed), field);
            followed->last.clear();
        };
        told(_host.Set(box, "i32", Int(1)), "i32");
        told(_host.Set(box, *id, Int(2)), "node");
        told(_host.Set(box, "node.leaf.value", Int(3)), "node");
        told(_host.Set(box, "numbers[1]", Int(4)), "numbers");
        told(_host.Set(box, "items[1].id", Int(5)), "items");
        told(_host.Set(box, "spatial", ScriptValue(Vec3{1.0f, 2.0f, 3.0f})), "spatial");
        told(_host.Set(box, "spatial.y", Number(6.0)), "spatial");
        told(_host.Set(node, "level", Int(7)), "node");
        told(_host.Set(leaf, "value", Int(8)), "node");
        told(_host.Set(leaf, "spot.x", Number(9.0)), "node");
        told(_host.Set(deep, "spot", ScriptValue(Vec3{1.0f, 1.0f, 1.0f})), "node");

        EXPECT_EQ(CodeOf(_host.Set(box, "locked", Int(1))), "read_only");
        EXPECT_EQ(CodeOf(_host.Set(box, "health", Int(101))), "out_of_range");
        EXPECT_EQ(CodeOf(_host.Set(box, "planar", ScriptValue(Vec3{}))), "type_mismatch");
        EXPECT_EQ(CodeOf(_host.Set(box, "bounded.x", Number(11.0))), "out_of_range");
        EXPECT_EQ(CodeOf(_host.Set(box, "name", Text("not interned by a follower"))), "interning");
        EXPECT_EQ(CodeOf(_host.Set(box, "nope", Int(1))), "not_found");
        EXPECT_EQ(CodeOf(_host.Set(HandleOf(_host.Child(box, "frozen")), "level", Int(1))), "read_only");
        EXPECT_EQ(followed->writes, accepted) << "a refused write is told to nobody";
    }

    TEST_F(ScriptHostTest, TheOwnerMayEndTheHandleWhileItIsTold) {
        auto followed = New<FollowedBox>(_box);
        const ScriptHandle box = HandleOf(_host.Follow(followed, true));
        const ScriptHandle node = HandleOf(_host.Child(box, "node"));
        FollowedBox& object = *followed;
        followed = {};

        // The host alone holds it now; the hook ends the handle and makes the host's slots move
        ScriptBox other;
        object.onWritten = [this, box, &other, &object] {
            EXPECT_TRUE(_host.Detach(box).has_value());
            for (int32_t i = 0; i < 64; ++i) {
                HandleOf(_host.Attach(TypedRef::Of(other)));
            }
            EXPECT_EQ(object.GetRefCount(), 1) << "the write holds it until the hook returns";
        };
        EXPECT_TRUE(_host.Set(node, "level", Int(3)).has_value());
        EXPECT_EQ(_box.node.level, 3);
        EXPECT_EQ(CodeOf(_host.Get(node, "level")), "stale_handle");
    }

    TEST_F(ScriptHostTest, DetachReleasesTheFollowedObject) {
        const auto followed = New<FollowedBox>(_box);
        const ScriptHandle box = HandleOf(_host.Follow(followed));
        HandleOf(_host.Child(box, "node"));
        EXPECT_EQ(followed->GetRefCount(), 2);
        EXPECT_TRUE(_host.Detach(box).has_value());
        EXPECT_EQ(followed->GetRefCount(), 1);
    }

    TEST_F(ScriptHostTest, ASteadyWriteThroughAFollowedHandleAllocatesNothing) {
        const auto followed = New<FollowedBox>(_box);
        const ScriptHandle box = HandleOf(_host.Follow(followed));
        const ScriptHandle node = HandleOf(_host.Child(box, "node"));
        const TypeInfo& type = Require(TypeRegistry::GetInstance().Find("ScriptBox"));
        const auto id = _host.ResolveProperty(type, "node.leaf.value");
        ASSERT_TRUE(id.has_value());

        const auto frame = [&] {
            bool ok = true;
            ok &= _host.Set(box, "i32", Int(3)).has_value();
            ok &= _host.Set(box, *id, Int(5)).has_value();
            ok &= _host.Set(box, "node.leaf.value", Int(4)).has_value();
            ok &= _host.Set(node, "level", Int(6)).has_value();
            EXPECT_TRUE(ok);
        };
        frame();
        ExpectNoAllocations(frame);
    }

    TEST_F(ScriptHostTest, ARootHandleFollowsTheRoot) {
        EXPECT_EQ(CodeOf(_host.Root("nothing")), "unknown_root");
        const ScriptHandle box = Box();
        EXPECT_EQ(Box(), box);
        const ScriptHandle node = HandleOf(_host.Child(box, "node"));

        ScriptBox other;
        other.node.level = 77;
        _shown = &other;
        EXPECT_EQ(Held<int64_t>(_host.Get(node, "level")), 77);
        EXPECT_TRUE(_host.Set(box, "i32", Int(1)).has_value());
        EXPECT_EQ(other.i32, 1);
        EXPECT_EQ(_box.i32, -32);

        _shown = nullptr;
        EXPECT_EQ(CodeOf(_host.Get(box, "i32")), "no_object");
        EXPECT_EQ(CodeOf(_host.Get(node, "level")), "no_object");
        EXPECT_EQ(CodeOf(_host.Root("box")), "no_object");
        _shown = &_box;
        EXPECT_EQ(Held<int64_t>(_host.Get(node, "level")), 2);

        // An object of another type under the same root: the child is found again by its path
        ScriptOtherBox another;
        another.node.level = 5;
        _roots.Register("box", ControlRoot{[&another] { return TypedRef::Of(another); }, false});
        EXPECT_EQ(Held<int64_t>(_host.Get(node, "level")), 5);
        EXPECT_EQ(CodeOf(_host.Get(box, "i32")), "not_found");
        const auto type = _host.TypeOf(box);
        ASSERT_TRUE(type.has_value());
        EXPECT_EQ((*type)->Name(), "ScriptOtherBox");
    }

    TEST_F(ScriptHostTest, ASteadyReadAndWriteAllocateNothing) {
        const ScriptHandle box = Box();
        const ScriptHandle node = HandleOf(_host.Child(box, "node"));
        const auto type = _host.TypeOf(box);
        ASSERT_TRUE(type.has_value());
        const auto id = _host.ResolveProperty(**type, "node.leaf.value");
        const auto vector = _host.ResolveProperty(**type, "spatial");
        ASSERT_TRUE(id.has_value() && vector.has_value());

        const auto frame = [&] {
            bool ok = true;
            ok &= _host.Get(box, "i32").has_value();
            ok &= _host.Set(box, "i32", Int(3)).has_value();
            ok &= _host.Get(box, "flag").has_value();
            ok &= _host.Set(box, "ratio", Number(0.5)).has_value();
            ok &= _host.Get(box, "node.leaf.value").has_value();
            ok &= _host.Set(box, "node.leaf.value", Int(4)).has_value();
            ok &= _host.Get(box, *id).has_value();
            ok &= _host.Set(box, *id, Int(5)).has_value();
            ok &= _host.Get(box, "spatial").has_value();
            ok &= _host.Set(box, "spatial", ScriptValue(Vec3{1.0f, 2.0f, 3.0f})).has_value();
            ok &= _host.Get(box, *vector).has_value();
            ok &= _host.Set(box, *vector, ScriptValue(Vec3{4.0f, 5.0f, 6.0f})).has_value();
            ok &= _host.Get(box, "text").has_value();
            ok &= _host.Get(box, "node").has_value();
            ok &= _host.Get(node, "leaf").has_value();
            ok &= _host.Set(node, "level", Int(6)).has_value();
            EXPECT_TRUE(ok);
        };
        frame();
        ExpectNoAllocations(frame);
    }

}  // namespace BECore::Tests
