// The Luau binding (LuauHost): a script reads, writes and calls reflected objects through roots, without a scene; every refusal is a Lua error
// with the code's name; the steady paths allocate neither in the engine nor in the VM.

#include <BECore/Profiler/Alloc/AllocTracker.h>
#include <BECore/ScriptTestTypes.h>
#include <BECore/Scripting/ScriptHost.h>
#include <Common/AllocCheck.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <LuauHost/LuauVm.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    using namespace ScriptTestData;

    namespace {

        /// `refused(code, f)`: @p f fails under `pcall` with an error of that code
        constexpr const char* kPrelude = R"(
            function refused(code, f)
                local ok, message = pcall(f)
                assert(not ok, "it ran, though " .. code .. " was expected")
                assert(string.find(message, code .. ": ", 1, true), code .. " was expected, got " .. message)
            end
        )";

        class LuauHostTest : public ::testing::Test {
        protected:
            LuauHostTest() {
                _box.numbers = {1, 2, 3};
                _box.items.resize(2);
                _box.items[0].id = 10;
                _box.items[1].name = "second";
                _roots.Register("box", ControlRoot{[this] { return _other != nullptr ? TypedRef::Of(*_other) : TypedRef::Of(_box); }, false});
                _roots.Register("shop", ControlRoot{[this] { return TypedRef::Of(_shop); }, false});
                _roots.Register("fixed", ControlRoot{[this] { return TypedRef::Of(static_cast<const ScriptWorkshop&>(_shop)); }, false});
                _roots.Register("gone", ControlRoot{[] { return TypedRef{}; }, false});
                Run(kPrelude);
            }

            void Run(StringView source) {
                const auto result = _vm.Run("test", source);
                EXPECT_TRUE(result.has_value()) << result.error().c_str();
            }

            /// The message of a chunk that must fail
            String Failure(StringView source) {
                const auto result = _vm.Run("test", source);
                if (result.has_value()) {
                    ADD_FAILURE() << "the chunk ran";
                    return {};
                }
                return result.error();
            }

            void Call(StringView function) {
                const auto result = _vm.CallGlobal(function);
                EXPECT_TRUE(result.has_value()) << result.error().c_str();
            }

            ScriptBox _box;
            ScriptOtherBox* _other = nullptr;
            ScriptWorkshop _shop;
            ControlRoots _roots;
            ScriptHost _host{_roots};
            LuauVm _vm{_host};
        };

    }  // namespace

    TEST_F(LuauHostTest, ReadsEveryKindOfValue) {
        _box.planar = {1.0f, 2.0f};
        _box.spatial = {3.0f, 4.0f, 5.0f};
        _box.weights = {6.0f, 7.0f, 8.0f, 9.0f};
        _box.cell = {-2, 3};
        _box.area = {1.0f, 2.0f, 3.0f, 4.0f};
        _box.tint = Color{10, 20, 30, 40};
        _box.tag = "tag";
        _box.name = "nick"_intern;
        _box.maybe = 12;
        Run(R"(
            local box = bagi.root("box")
            assert(box.flag == false)
            assert(box.i8 == -8 and box.i16 == -16 and box.i32 == -32 and box.i64 == -64)
            assert(box.u8 == 8 and box.u16 == 16 and box.u32 == 32 and box.u64 == 64)
            assert(box.ratio == 0.25 and box.wide == 0.125)
            assert(box.mode == "Walk")
            assert(box.text == "text" and box.tag == "tag" and box.name == "nick")
            assert(box.planar == vector.create(1, 2, 0))
            assert(box.spatial == vector.create(3, 4, 5))
            assert(box.cell == vector.create(-2, 3, 0))
            assert(box.weights.x == 6 and box.weights.w == 9)
            assert(box.turn.w == 1)
            assert(box.area.w == 3 and box.area.h == 4)
            assert(box.tint.r == 10 and box.tint.a == 40)
            assert(box.maybe == 12)
            refused("not_found", function() return box.maybeSpot end)
            assert(box.locked == 7 and box.secret == 8)
        )");
    }

    TEST_F(LuauHostTest, WritesEveryKindOfValue) {
        // A write engages no empty Optional
        _box.maybe = 0;
        Run(R"(
            local box = bagi.root("box")
            box.flag = true
            box.i8 = -1
            box.u64 = 2^53
            box.ratio = 2
            box.wide = 1.5
            box.mode = "Run"
            box.text = "written"
            box.tag = "new"
            box.planar = vector.create(1, 2, 0)
            box.spatial = vector.create(3, 4, 5)
            box.cell = vector.create(-2, 3, 0)
            box.weights = {x = 1, y = 2, z = 3, w = 4}
            box.turn = {x = 0.5, y = 0.5, z = 0.5, w = 0.5}
            box.area = {x = 1, y = 2, w = 3, h = 4}
            box.tint = {r = 1, g = 2, b = 3, a = 4}
            box.maybe = 3
        )");
        EXPECT_TRUE(_box.flag);
        EXPECT_EQ(_box.i8, -1);
        EXPECT_EQ(_box.u64, uint64_t{1} << 53);
        EXPECT_FLOAT_EQ(_box.ratio, 2.0f);
        EXPECT_DOUBLE_EQ(_box.wide, 1.5);
        EXPECT_EQ(_box.mode, ScriptMode::Run);
        EXPECT_EQ(_box.text, "written");
        EXPECT_EQ(StringView(_box.tag.c_str()), "new");
        EXPECT_EQ(_box.planar, (Vec2{1.0f, 2.0f}));
        EXPECT_EQ(_box.spatial, (Vec3{3.0f, 4.0f, 5.0f}));
        EXPECT_EQ(_box.cell, (IVec2{-2, 3}));
        EXPECT_EQ(_box.weights, (Vec4{1.0f, 2.0f, 3.0f, 4.0f}));
        EXPECT_EQ(_box.turn, (Quat{0.5f, 0.5f, 0.5f, 0.5f}));
        EXPECT_FLOAT_EQ(_box.area.h, 4.0f);
        EXPECT_EQ(_box.tint.b, 3);
        ASSERT_TRUE(_box.maybe.has_value());
        EXPECT_EQ(*_box.maybe, 3);
    }

    TEST_F(LuauHostTest, NestedObjectsAreTheSameValueEachTime) {
        Run(R"(
            local box = bagi.root("box")
            assert(box == bagi.root("box"))
            assert(box.node == box.node and box.node.leaf == box.node.leaf)
            box.node.leaf.value = 5
            box.node.leaf.spot = vector.create(1, 1, 1)
            bagi.set(box, "node.level", 6)
            assert(bagi.get(box, "node.leaf.value") == 5)
            assert(bagi.get(box.node, "leaf") ~= nil)
            assert(getmetatable(box) == "bagi.object")
        )");
        EXPECT_EQ(_box.node.leaf.value, 5);
        EXPECT_EQ(_box.node.leaf.spot, (Vec3{1.0f, 1.0f, 1.0f}));
        EXPECT_EQ(_box.node.level, 6);
    }

    TEST_F(LuauHostTest, ListElementsAreReachedByPath) {
        Run(R"(
            local box = bagi.root("box")
            assert(bagi.get(box, "numbers[1]") == 2)
            bagi.set(box, "numbers[2]", 30)
            assert(bagi.get(box, "items[0].id") == 10)
            bagi.set(box, "items[1].name", "renamed")
            assert(bagi.get(box, "items[1].name") == "renamed")
            refused("not_a_value", function() return box.numbers end)
            refused("not_found", function() return bagi.get(box, "numbers[7]") end)
        )");
        EXPECT_EQ(_box.numbers[2], 30);
        EXPECT_EQ(_box.items[1].name, "renamed");
    }

    TEST_F(LuauHostTest, CallsMethods) {
        Run(R"(
            local tool = bagi.root("shop").tool
            assert(tool:Not(true) == false)
            assert(tool:Add(1, 2) == 3)
            assert(tool:Widen(1, 2) == 3)
            assert(tool:Negate(5) == -5)
            assert(tool:Half(3) == 1.5)
            assert(tool:Twice(1.5) == 3)
            assert(tool:Echo("hello") == "hello")
            assert(tool:Length("abc") == 3)
            assert(tool:Next("Idle") == "Walk")
            assert(tool:Planar(vector.create(1, 2, 0)) == vector.create(2, 1, 0))
            assert(tool:Sum(vector.create(1, 2, 3), vector.one) == vector.create(2, 3, 4))
            assert(tool:Weights({x = 1, y = 2, z = 3, w = 4}).w == 4)
            assert(tool:Cell(vector.create(4, 5, 0)) == vector.create(4, 5, 0))
            assert(tool:Turn({x = 0, y = 0, z = 0, w = 1}).w == 1)
            assert(tool:Area({x = 1, y = 2, w = 3, h = 4}).h == 4)
            assert(tool:Tint({r = 1, g = 2, b = 3, a = 4}).g == 2)
            assert(tool:Maybe(8) == 8)
            assert(tool:Maybe() == nil and tool:Maybe(nil) == nil)
            assert(tool:MaybeSpot(vector.create(1, 1, 1)) == vector.create(1, 1, 1))
            assert(tool:Touch() == nil)
            assert(tool:Count() == tool.calls)
        )");
        EXPECT_GT(_shop.tool.calls, 0);
    }

    TEST_F(LuauHostTest, EveryRefusalReachesTheScriptWithItsCode) {
        Run(R"(
            local box = bagi.root("box")
            local shop = bagi.root("shop")
            local tool = shop.tool
            refused("unknown_root", function() return bagi.root("nothing") end)
            refused("no_object", function() return bagi.root("gone") end)
            refused("not_found", function() return box.nothing end)
            refused("not_found", function() box.nothing = 1 end)
            refused("not_found", function() return box[1] end)
            refused("not_found", function() return tool:NoSuchMethod() end)
            refused("invalid_path", function() return bagi.get(box, "node..leaf") end)
            refused("type_mismatch", function() box.flag = 1 end)
            refused("type_mismatch", function() box.i32 = 1.5 end)
            refused("type_mismatch", function() box.spatial = {x = 1, y = 2, z = 3} end)
            refused("type_mismatch", function() box.weights = {x = 1, y = 2, z = 3} end)
            refused("type_mismatch", function() box.planar = vector.create(1, 2, 3) end)
            refused("type_mismatch", function() box.text = {} end)
            refused("type_mismatch", function() box.text = print end)
            refused("out_of_range", function() box.health = 101 end)
            refused("out_of_range", function() box.u8 = 256 end)
            refused("out_of_range", function() box.tint = {r = 256, g = 0, b = 0, a = 0} end)
            refused("out_of_range", function() box.bounded = vector.create(11, 0, 0) end)
            refused("read_only", function() box.locked = 1 end)
            refused("read_only", function() box.frozen.level = 1 end)
            refused("read_only", function() bagi.set(box, "frozen.leaf.value", 1) end)
            refused("read_only", function() box.anchor = vector.create(1, 1, 0) end)
            refused("read_only", function() shop.frozen:Touch() end)
            refused("read_only", function() tool.Add = 1 end)
            refused("hidden", function() box.secret = 1 end)
            refused("hidden", function() shop.buried:Touch() end)
            refused("const_object", function() bagi.root("fixed").tool:Touch() end)
            refused("unsupported_type", function() box.text = nil end)
            refused("unsupported_type", function() box.text = box end)
            refused("unsupported_type", function() tool:Take(1) end)
            refused("unsupported_type", function() tool:List() end)
            refused("interning", function() box.name = "new" end)
            refused("interning", function() tool:Name("new") end)
            refused("bad_arguments", function() tool:Add(1) end)
            refused("bad_arguments", function() tool:Add(1, 2, 3) end)
            refused("bad_arguments", function() tool:Add("1", 2) end)
            refused("bad_arguments", function() tool:Add(1.5, 2) end)
            refused("bad_arguments", function() tool:Planar({x = 1, y = 2}) end)
            refused("bad_arguments", function() tool.Add(1, 2) end)
            refused("bad_arguments", function() return bagi.get(box) end)
            refused("bad_arguments", function() bagi.set(box, "i32") end)
            refused("bad_arguments", function() return bagi.root(1) end)
            refused("unknown_method", function() local add = tool.Add; add(box, 1, 2) end)
        )");
        EXPECT_EQ(_shop.tool.calls, 0);
        EXPECT_EQ(_box.i32, -32);
        EXPECT_EQ(_box.health, 50);
    }

    TEST_F(LuauHostTest, TheDoubleMathTypesAreTablesInFullPrecision) {
        constexpr double fine = 0.1 + 1e-12;  // no float holds it
        _box.spatialDouble = {fine, 1e300, -fine};
        Run(R"(
            local fine = 0.1 + 1e-12
            local box = bagi.root("box")
            local spot = box.spatialDouble
            assert(type(spot) == "table")
            assert(spot.x == fine and spot.y == 1e300 and spot.z == -fine)
            box.planarDouble = {x = fine, y = 1e300}
            box.weightsDouble = {x = fine, y = 1e300, z = -1e300, w = -fine}
            bagi.set(box, "turnDouble", {x = fine, y = -fine, z = 1e300, w = -1e300})
            bagi.set(box, "spatialDouble.y", fine)

            local tool = bagi.root("shop").tool
            local planar = tool:PlanarDouble({x = fine, y = 1e300})
            assert(planar.x == 1e300 and planar.y == fine)
            local sum = tool:SumDouble({x = fine, y = 1e300, z = 1}, {x = 1e-12, y = 0, z = fine})
            assert(sum.x == fine + 1e-12 and sum.y == 1e300 and sum.z == 1 + fine)
            assert(tool:WeightsDouble(box.weightsDouble).x == fine)
            assert(tool:TurnDouble(box.turnDouble).y == -fine)
            assert(tool:MaybeSpotDouble(spot).z == -fine)
        )");
        EXPECT_EQ(_box.planarDouble, (Vec2d{fine, 1e300}));
        EXPECT_EQ(_box.weightsDouble, (Vec4d{fine, 1e300, -1e300, -fine}));
        EXPECT_EQ(_box.turnDouble, (Quatd{fine, -fine, 1e300, -1e300}));
        EXPECT_EQ(_box.spatialDouble, (Vec3d{fine, fine, -fine}));
    }

    TEST_F(LuauHostTest, ADoubleMathValueTakesNeitherAVectorNorAPartOfItsTable) {
        Run(R"(
            local box = bagi.root("box")
            local tool = bagi.root("shop").tool
            refused("type_mismatch", function() box.planarDouble = vector.create(1, 2, 0) end)
            refused("type_mismatch", function() box.spatialDouble = vector.one end)
            refused("type_mismatch", function() bagi.set(box, "spatialDouble", vector.one) end)
            refused("type_mismatch", function() box.weightsDouble = vector.one end)
            refused("type_mismatch", function() box.turnDouble = vector.one end)
            refused("type_mismatch", function() box.spatialDouble = {x = 1, y = 2} end)
            refused("type_mismatch", function() box.spatial = box.spatialDouble end)
            refused("bad_arguments", function() tool:SumDouble(vector.one, vector.one) end)
            refused("bad_arguments", function() tool:MaybeSpotDouble(vector.one) end)
            refused("bad_arguments", function() tool:PlanarDouble({x = 1}) end)
        )");
        EXPECT_EQ(_shop.tool.calls, 0);
        EXPECT_EQ(_box.planarDouble, Vec2d{});
        EXPECT_EQ(_box.spatialDouble, Vec3d{});
        EXPECT_EQ(_box.weightsDouble, Vec4d{});
        EXPECT_EQ(_box.turnDouble, Quatd{});
        EXPECT_EQ(_box.spatial, Vec3{});
    }

    TEST_F(LuauHostTest, AnIntegerAScriptCannotHoldIsRefused) {
        _box.i64 = (int64_t{1} << 53) + 1;
        _box.cell = {(1 << 24) + 1, 0};
        Run(R"(
            local box = bagi.root("box")
            refused("out_of_range", function() return box.i64 end)
            refused("out_of_range", function() return box.cell end)
        )");
    }

    TEST_F(LuauHostTest, AnErrorNamesTheChunkAndTheLine) {
        EXPECT_NE(Failure("local a = 1\nlocal b = (").find("test:2:"), String::npos);
        const String refusal = Failure("local box = bagi.root('box')\n\nbox.health = 101");
        EXPECT_NE(refusal.find("test:3: out_of_range: "), String::npos) << refusal.c_str();
        EXPECT_NE(Failure("\nerror('mine')").find("test:2: mine"), String::npos);
        EXPECT_NE(Failure("error({})").find("table"), String::npos);
        const auto missing = _vm.CallGlobal("nothing");
        ASSERT_FALSE(missing.has_value());
        EXPECT_NE(missing.error().find("nothing"), String::npos);
    }

    TEST_F(LuauHostTest, ADetachedObjectIsStale) {
        ScriptLeaf leaf;
        ScriptNode node;
        const auto first = _host.Attach(TypedRef::Of(node));
        ASSERT_TRUE(first.has_value());
        ASSERT_TRUE(_vm.SetGlobal("self", *first).has_value());
        Run("inner = self.leaf; self.level = 4; inner.value = 5");
        EXPECT_EQ(node.level, 4);
        EXPECT_EQ(node.leaf.value, 5);

        ASSERT_TRUE(_host.Detach(*first).has_value());
        EXPECT_FALSE(_vm.SetGlobal("self", *first).has_value());
        const auto second = _host.Attach(TypedRef::Of(leaf));
        ASSERT_TRUE(second.has_value());
        ASSERT_TRUE(_vm.SetGlobal("other", *second).has_value());
        Run(R"(
            refused("stale_handle", function() return self.level end)
            refused("stale_handle", function() inner.value = 6 end)
            refused("stale_handle", function() return bagi.get(self, "level") end)
            assert(other.value == 1 and other ~= self and other ~= inner)
        )");
        EXPECT_EQ(node.leaf.value, 5);
    }

    TEST_F(LuauHostTest, FrozenGlobalsRefuseAGlobalFromCpp) {
        const auto handle = _host.Root("box");
        ASSERT_TRUE(handle.has_value());
        Run("table.freeze(getfenv(0))");
        EXPECT_FALSE(_vm.SetGlobal("self", *handle).has_value());
        Run("assert(self == nil)");
    }

    TEST_F(LuauHostTest, ARootThatGivesAnotherTypeHasItsMembers) {
        ScriptOtherBox other;
        other.title = "other";
        other.node.level = 9;
        Run("box = bagi.root('box'); assert(box.node.level == 2 and box.health == 50)");
        _other = &other;
        Run(R"(
            assert(box == bagi.root("box"))
            assert(box.title == "other" and box.node.level == 9)
            refused("not_found", function() return box.health end)
        )");
    }

    TEST_F(LuauHostTest, RepeatedErrorsLeaveNothingAlive) {
        Run(R"(
            local box = bagi.root("box")
            local tool = bagi.root("shop").tool
            function failRead() return box.nothing end
            function failWrite() box.health = 101 end
            function failCall() tool:Add("one", 2) end
            function failPath() bagi.set(box, "frozen.leaf.value", 1) end
        )");
        const auto fail = [this] {
            for (const char* function : {"failRead", "failWrite", "failCall", "failPath"}) {
                EXPECT_FALSE(_vm.CallGlobal(function).has_value());
            }
        };
        const auto live = [] {
            const AllocTotals totals = AllocTracker::GetTotals();
            return totals.count - totals.frees;
        };
        fail();
        _vm.CollectGarbage();
        const LuauMemoryStats before = _vm.GetMemoryStats();
        const uint64_t engineBefore = live();
        for (int i = 0; i < 100; ++i) {
            fail();
        }
        _vm.CollectGarbage();
        const LuauMemoryStats after = _vm.GetMemoryStats();
        // Zeros without the tracker, where the VM's own numbers still hold
        EXPECT_EQ(live(), engineBefore);
        EXPECT_EQ(after.liveBlocks, before.liveBlocks);
        EXPECT_EQ(after.heapBytes, before.heapBytes);
    }

    TEST_F(LuauHostTest, ASteadyLoopAllocatesNothing) {
        Run(R"(
            local ticks = 0
            function tick()
                local box = bagi.root("box")
                local tool = bagi.root("shop").tool
                for i = 1, 20 do
                    ticks += 1
                    box.i32 = box.i32 + 1
                    box.wide = box.wide + 0.5
                    box.flag = not box.flag
                    box.node.leaf.value = box.node.leaf.value + tool:Add(1, 0)
                    box.spatial = box.spatial + vector.one
                    box.planar = tool:Planar(box.planar)
                    assert(box.mode == "Walk" and box.text == "text")
                end
            end
        )");
        Call("tick");
        Call("tick");
        _vm.SetGarbageCollection(false);
        const LuauMemoryStats before = _vm.GetMemoryStats();
        ExpectNoAllocations([this] {
            for (int i = 0; i < 10; ++i) {
                Call("tick");
            }
        });
        const LuauMemoryStats after = _vm.GetMemoryStats();
        _vm.SetGarbageCollection(true);
        EXPECT_EQ(after.allocations, before.allocations);
        EXPECT_EQ(after.heapBytes, before.heapBytes);
        EXPECT_EQ(_box.node.leaf.value, 1 + 20 * 12);
    }

}  // namespace BECore::Tests
