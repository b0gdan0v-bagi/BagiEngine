// Method calls of the script host (BECore/Scripting/ScriptHost.h): every kind of argument and result, and the refusals, none of which
// may run the method. The generated code of the test types is included in ScriptHostTest.cpp.

#include <BECore/ScriptTestTypes.h>
#include <BECore/Scripting/ScriptHost.h>
#include <Common/AllocCheck.h>
#include <Common/FreshText.h>
#include <Common/Printers.h>
#include <gtest/gtest.h>
#include <limits>

namespace BECore::Tests {

    using namespace ScriptTestData;

    namespace {

        using CallResult = std::expected<ScriptValue, ScriptError>;

        StringView CodeOf(const CallResult& result) {
            return result.has_value() ? StringView("ok") : EnumUtils<ScriptStatus>::ToString(result.error().code);
        }

        /// The value a call gave, or a default-made one with a failure of the case
        template <typename T>
        T Held(const CallResult& result) {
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

        ScriptValue Int(int64_t value) {
            return ScriptValue(std::in_place_type<int64_t>, value);
        }

        ScriptValue Number(double value) {
            return ScriptValue(std::in_place_type<double>, value);
        }

        ScriptValue Text(StringView value) {
            return ScriptValue(std::in_place_type<StringView>, value);
        }

        class ScriptCallTest : public ::testing::Test {
        protected:
            ScriptCallTest() {
                _roots.Register("shop", ControlRoot{[this] { return TypedRef::Of(_shop); }, false});
                const auto root = _host.Root("shop");
                if (root.has_value()) {
                    const auto tool = _host.Child(*root, "tool");
                    _tool = tool.value_or(ScriptHandle{});
                    _root = *root;
                }
            }

            template <typename... TArgs>
            CallResult Call(ScriptHandle handle, StringView method, TArgs&&... args) {
                const Array<ScriptValue, sizeof...(TArgs)> values{ScriptValue(std::forward<TArgs>(args))...};
                return _host.Call(handle, method, Span<const ScriptValue>(values.data(), values.size()));
            }

            ScriptWorkshop _shop;
            ControlRoots _roots;
            ScriptHost _host{_roots};
            ScriptHandle _root;
            ScriptHandle _tool;
        };

    }  // namespace

    TEST_F(ScriptCallTest, EveryKindOfArgumentAndResultCrosses) {
        EXPECT_FALSE(Held<bool>(Call(_tool, "Not", ScriptValue(std::in_place_type<bool>, true))));
        EXPECT_EQ(Held<int64_t>(Call(_tool, "Add", Int(2), Int(3))), 5);
        EXPECT_EQ(Held<uint64_t>(Call(_tool, "Widen", Int(200), ScriptValue(std::in_place_type<uint64_t>, uint64_t{1} << 63U))), (uint64_t{1} << 63U) + 200);
        EXPECT_EQ(Held<int64_t>(Call(_tool, "Negate", Int(7))), -7);
        EXPECT_DOUBLE_EQ(Held<double>(Call(_tool, "Half", Int(5))), 2.5);
        EXPECT_DOUBLE_EQ(Held<double>(Call(_tool, "Twice", Number(0.75))), 1.5);
        EXPECT_EQ(Held<StringView>(Call(_tool, "Echo", Text("a text longer than the small string buffer"))), "a text longer than the small string buffer");
        EXPECT_EQ(Held<uint64_t>(Call(_tool, "Length", Text("abc"))), 3U);
        EXPECT_EQ(Held<StringView>(Call(_tool, "Next", Text("Idle"))), "Walk");
        EXPECT_EQ(Held<Vec2>(Call(_tool, "Planar", ScriptValue(Vec2{1.0f, 2.0f}))), (Vec2{2.0f, 1.0f}));
        EXPECT_EQ(Held<Vec3>(Call(_tool, "Sum", ScriptValue(Vec3{1.0f, 2.0f, 3.0f}), ScriptValue(Vec3{4.0f, 5.0f, 6.0f}))), (Vec3{5.0f, 7.0f, 9.0f}));
        EXPECT_EQ(Held<Vec4>(Call(_tool, "Weights", ScriptValue(Vec4{1.0f, 2.0f, 3.0f, 4.0f}))), (Vec4{1.0f, 2.0f, 3.0f, 4.0f}));
        EXPECT_EQ(Held<IVec2>(Call(_tool, "Cell", ScriptValue(IVec2{-3, 4}))), (IVec2{-3, 4}));
        EXPECT_EQ(Held<Quat>(Call(_tool, "Turn", ScriptValue(Quat{0.5f, 0.5f, 0.5f, 0.5f}))), (Quat{0.5f, 0.5f, 0.5f, 0.5f}));
        const Rect area = Held<Rect>(Call(_tool, "Area", ScriptValue(Rect{1.0f, 2.0f, 3.0f, 4.0f})));
        EXPECT_FLOAT_EQ(area.x, 1.0f);
        EXPECT_FLOAT_EQ(area.h, 4.0f);
        const Color tint = Held<Color>(Call(_tool, "Tint", ScriptValue(Color{10, 20, 30, 40})));
        EXPECT_EQ(tint.r, 10);
        EXPECT_EQ(tint.a, 40);
        EXPECT_EQ(Held<int64_t>(Call(_tool, "Maybe", Int(8))), 8);
        EXPECT_EQ(Held<Vec3>(Call(_tool, "MaybeSpot", ScriptValue(Vec3{1.0f, 1.0f, 1.0f}))), (Vec3{1.0f, 1.0f, 1.0f}));
        static_cast<void>(Held<std::monostate>(Call(_tool, "Touch")));
        EXPECT_EQ(Held<int64_t>(Call(_tool, "Count")), _shop.tool.calls);
    }

    TEST_F(ScriptCallTest, AnOptionalMayBeLeftOutOrBeNoValue) {
        static_cast<void>(Held<std::monostate>(Call(_tool, "Maybe")));
        static_cast<void>(Held<std::monostate>(Call(_tool, "Maybe", ScriptValue{})));
        static_cast<void>(Held<std::monostate>(Call(_tool, "MaybeSpot")));
        EXPECT_EQ(_shop.tool.calls, 3);
    }

    TEST_F(ScriptCallTest, TheDoubleMathTypesCrossInFullPrecision) {
        constexpr double fine = 0.1 + 1e-12;  // no float holds it
        constexpr double huge = 1e300;
        EXPECT_EQ(Held<Vec2d>(Call(_tool, "PlanarDouble", ScriptValue(Vec2d{fine, huge}))), (Vec2d{huge, fine}));
        EXPECT_EQ(Held<Vec3d>(Call(_tool, "SumDouble", ScriptValue(Vec3d{fine, huge, 1.0}), ScriptValue(Vec3d{1e-12, 0.0, fine}))), (Vec3d{fine + 1e-12, huge, 1.0 + fine}));
        EXPECT_EQ(Held<Vec4d>(Call(_tool, "WeightsDouble", ScriptValue(Vec4d{fine, huge, -huge, -fine}))), (Vec4d{fine, huge, -huge, -fine}));
        EXPECT_EQ(Held<Quatd>(Call(_tool, "TurnDouble", ScriptValue(Quatd{fine, -fine, huge, -huge}))), (Quatd{fine, -fine, huge, -huge}));
        EXPECT_EQ(Held<Vec3d>(Call(_tool, "MaybeSpotDouble", ScriptValue(Vec3d{fine, huge, -fine}))), (Vec3d{fine, huge, -fine}));
        static_cast<void>(Held<std::monostate>(Call(_tool, "MaybeSpotDouble")));
        EXPECT_EQ(_shop.tool.calls, 6);
    }

    TEST_F(ScriptCallTest, AMathValueOfTheOtherScalarIsNoArgument) {
        EXPECT_EQ(CodeOf(Call(_tool, "PlanarDouble", ScriptValue(Vec2{}))), "bad_arguments");
        EXPECT_EQ(CodeOf(Call(_tool, "SumDouble", ScriptValue(Vec3d{}), ScriptValue(Vec3{}))), "bad_arguments");
        EXPECT_EQ(CodeOf(Call(_tool, "WeightsDouble", ScriptValue(Vec4{}))), "bad_arguments");
        EXPECT_EQ(CodeOf(Call(_tool, "TurnDouble", ScriptValue(Quat{}))), "bad_arguments");
        EXPECT_EQ(CodeOf(Call(_tool, "MaybeSpotDouble", ScriptValue(Vec3{}))), "bad_arguments");
        EXPECT_EQ(CodeOf(Call(_tool, "Planar", ScriptValue(Vec2d{}))), "bad_arguments");
        EXPECT_EQ(_shop.tool.calls, 0);
    }

    TEST_F(ScriptCallTest, ARefusedArgumentNeverRunsTheMethod) {
        const float nan = std::numeric_limits<float>::quiet_NaN();
        EXPECT_EQ(CodeOf(Call(_tool, "Add", Int(1))), "bad_arguments");
        EXPECT_EQ(CodeOf(Call(_tool, "Add", Int(1), ScriptValue{})), "bad_arguments");
        EXPECT_EQ(CodeOf(Call(_tool, "Add", Int(1), Int(2), Int(3))), "bad_arguments");
        EXPECT_EQ(CodeOf(Call(_tool, "Touch", Int(1))), "bad_arguments");
        EXPECT_EQ(CodeOf(Call(_tool, "Add", Int(1), Number(2.0))), "bad_arguments");
        EXPECT_EQ(CodeOf(Call(_tool, "Add", Int(1), Int(int64_t{1} << 40))), "bad_arguments");
        EXPECT_EQ(CodeOf(Call(_tool, "Widen", Int(-1), Int(0))), "bad_arguments");
        EXPECT_EQ(CodeOf(Call(_tool, "Not", Int(1))), "bad_arguments");
        EXPECT_EQ(CodeOf(Call(_tool, "Half", Number(1e39))), "bad_arguments");
        EXPECT_EQ(CodeOf(Call(_tool, "Echo", Int(1))), "bad_arguments");
        EXPECT_EQ(CodeOf(Call(_tool, "Echo", ScriptValue(Vec2{}))), "bad_arguments");
        EXPECT_EQ(CodeOf(Call(_tool, "Add", Int(1), ScriptValue(_tool))), "bad_arguments");
        EXPECT_EQ(CodeOf(Call(_tool, "Length", Text("too long"))), "bad_arguments");
        EXPECT_EQ(CodeOf(Call(_tool, "Next", Text("Fly"))), "bad_arguments");
        EXPECT_EQ(CodeOf(Call(_tool, "Next", Int(1))), "bad_arguments");
        EXPECT_EQ(CodeOf(Call(_tool, "Planar", ScriptValue(Vec3{}))), "bad_arguments");
        EXPECT_EQ(CodeOf(Call(_tool, "Planar", Int(1))), "bad_arguments");
        EXPECT_EQ(CodeOf(Call(_tool, "Planar", ScriptValue(Vec2{1.0f, nan}))), "bad_arguments");
        EXPECT_EQ(CodeOf(Call(_tool, "Maybe", Text("8"))), "bad_arguments");
        EXPECT_EQ(CodeOf(Call(_tool, "MaybeSpot", ScriptValue(Vec2{}))), "bad_arguments");
        EXPECT_EQ(_shop.tool.calls, 0);

        const CallResult named = Call(_tool, "Add", Int(1), Number(2.0));
        ASSERT_FALSE(named.has_value());
        EXPECT_NE(named.error().message.find("'second'"), String::npos) << named.error().message.c_str();
    }

    TEST_F(ScriptCallTest, AMethodAScriptCannotCallDoesNotRun) {
        EXPECT_EQ(CodeOf(Call(_tool, "Take", Int(1))), "unsupported_type");
        EXPECT_EQ(CodeOf(Call(_tool, "List")), "unsupported_type");
        EXPECT_EQ(CodeOf(Call(_tool, "Item")), "unsupported_type");
        EXPECT_EQ(CodeOf(Call(_tool, "Place", Int(1))), "unsupported_type");
        EXPECT_EQ(CodeOf(Call(_tool, "Self")), "not_callable");
        EXPECT_EQ(CodeOf(Call(_tool, "Nothing")), "unknown_method");
        EXPECT_EQ(CodeOf(Call(_root, "Touch")), "unknown_method");
        EXPECT_EQ(_shop.tool.calls, 0);
    }

    TEST_F(ScriptCallTest, AGuardedObjectTakesConstMethodsOnly) {
        const auto frozen = _host.Child(_root, "frozen");
        const auto buried = _host.Child(_root, "buried");
        const ScriptTool constant;
        const auto attached = _host.Attach(TypedRef::Of(constant));
        ASSERT_TRUE(frozen.has_value() && buried.has_value() && attached.has_value());

        EXPECT_EQ(CodeOf(Call(*frozen, "Touch")), "read_only");
        EXPECT_EQ(CodeOf(Call(*buried, "Touch")), "hidden");
        EXPECT_EQ(CodeOf(Call(*attached, "Touch")), "const_object");
        for (const ScriptHandle handle : {*frozen, *buried, *attached}) {
            EXPECT_EQ(Held<int64_t>(Call(handle, "Count")), 0);
        }

        ASSERT_TRUE(_host.Detach(*attached).has_value());
        EXPECT_EQ(CodeOf(Call(*attached, "Count")), "stale_handle");
    }

    TEST_F(ScriptCallTest, APoolStringArgumentNeedsInterningToBeAllowed) {
        const String refused = FreshText("a name a script may not intern");
        EXPECT_EQ(CodeOf(Call(_tool, "Name", Text(refused))), "interning");
        EXPECT_EQ(_shop.tool.calls, 0);

        const auto allowed = _host.Attach(TypedRef::Of(_shop.tool), true);
        ASSERT_TRUE(allowed.has_value());
        EXPECT_EQ(CodeOf(Call(*allowed, "Name", Text("an allowed name"))), "ok");
        EXPECT_EQ(Held<StringView>(Call(_tool, "Named")), "an allowed name");
    }

    TEST_F(ScriptCallTest, AMethodMayCallBackIntoTheHost) {
        struct Nested {
            ScriptCallTest_AMethodMayCallBackIntoTheHost_Test* test = nullptr;
            String echoed;
        };
        Nested nested{this, {}};
        _shop.tool.context = &nested;
        _shop.tool.inner = [](void* context) {
            auto& state = *static_cast<Nested*>(context);
            state.echoed = String(Held<StringView>(state.test->Call(state.test->_tool, "Echo", Text("the inner call writes a result of its own"))));
        };
        EXPECT_EQ(Held<StringView>(Call(_tool, "Wrap", Text("the outer result"))), "the outer result");
        EXPECT_EQ(nested.echoed, "the inner call writes a result of its own");
    }

    TEST_F(ScriptCallTest, ASteadyCallAllocatesNothing) {
        const Array<ScriptValue, 2> numbers{Int(2), Int(3)};
        const Array<ScriptValue, 2> vectors{ScriptValue(Vec3{1.0f, 2.0f, 3.0f}), ScriptValue(Vec3{4.0f, 5.0f, 6.0f})};
        const Array<ScriptValue, 2> doubles{ScriptValue(Vec3d{1.0, 2.0, 3.0}), ScriptValue(Vec3d{4.0, 5.0, 6.0})};
        const Array<ScriptValue, 1> color{ScriptValue(Color{1, 2, 3, 4})};
        const auto frame = [&] {
            bool ok = true;
            ok &= _host.Call(_tool, "Add", Span<const ScriptValue>(numbers.data(), numbers.size())).has_value();
            ok &= _host.Call(_tool, "Sum", Span<const ScriptValue>(vectors.data(), vectors.size())).has_value();
            ok &= _host.Call(_tool, "SumDouble", Span<const ScriptValue>(doubles.data(), doubles.size())).has_value();
            ok &= _host.Call(_tool, "Tint", Span<const ScriptValue>(color.data(), color.size())).has_value();
            ok &= _host.Call(_tool, "Maybe", Span<const ScriptValue>()).has_value();
            ok &= _host.Call(_tool, "Touch", Span<const ScriptValue>()).has_value();
            ok &= _host.Call(_tool, "Count", Span<const ScriptValue>()).has_value();
            EXPECT_TRUE(ok);
        };
        frame();
        ExpectNoAllocations(frame);
    }

}  // namespace BECore::Tests
