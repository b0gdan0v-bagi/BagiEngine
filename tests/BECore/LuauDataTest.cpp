// The state of a script as data (LuauHost/LuauData): what `LuauVm` takes of a value and makes again, what it leaves out, the XML of the data
// as a state dump holds it, and the state of `math.random`

#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Reflection/XmlSerializer.h>
#include <BECore/Scripting/ScriptHost.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <LuauHost/LuauData.h>
#include <LuauHost/LuauVm.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        bool Has(const String& text, StringView part) {
            return StringView(text.data(), text.size()).find(part) != StringView::npos;
        }

        class LuauDataTest : public ::testing::Test {
        protected:
            /// An instance of the class of @p source
            LuauRef Instance(StringView source) {
                auto loaded = _vm.LoadClass("script", source);
                if (!loaded) {
                    ADD_FAILURE() << loaded.error().c_str();
                    return {};
                }
                auto made = _vm.NewInstance(*loaded);
                if (!made) {
                    ADD_FAILURE() << made.error().c_str();
                    return {};
                }
                return std::move(*made);
            }

            /// What `self:make()` of @p object gives, as data
            LuauDataRead Read(const LuauRef& object) {
                auto value = _vm.CallForValue(object, "make");
                if (!value) {
                    ADD_FAILURE() << value.error().c_str();
                    return {};
                }
                return _vm.ReadData(*value, "state");
            }

            /// @p data written as a dump writes it and read back
            static String Write(const LuauData& data) {
                XmlSerializer serializer;
                WriteLuauData(serializer, "state", data);
                return serializer.SaveToString();
            }

            /// Whether @p xml, the `<state>` object in a root element, reads
            static bool Reads(StringView xml, LuauData& data) {
                XmlDeserializer reader;
                reader.SetStrictValues(true);
                if (!reader.LoadFromString(xml)) {
                    return false;
                }
                return ReadLuauData(reader, "state", data) && !reader.HasErrors();
            }

            static bool Reads(StringView xml) {
                LuauData data;
                return Reads(xml, data);
            }

            ControlRoots _roots;
            ScriptHost _host{_roots};
            LuauVm _vm{_host};
        };

    }  // namespace

    TEST_F(LuauDataTest, EveryKindGoesThroughTheTextOfADumpAndComesBackToTheScript) {
        const LuauRef self = Instance(R"(local T = {}
function T:make()
    return { flag = false, ["a b.c"] = -0.125, name = "line\nnext \"quoted\" <&>\t", empty = "", at = vector.create(1, -2, 0.5),
             list = { "one", "two", { deep = true } }, [0] = 7, [-3] = 8, none = {} }
end
function T:check(s)
    assert(s.flag == false and s["a b.c"] == -0.125 and s.name == "line\nnext \"quoted\" <&>\t" and s.empty == "")
    assert(s.at == vector.create(1, -2, 0.5))
    assert(#s.list == 3 and s.list[1] == "one" and s.list[2] == "two" and s.list[3].deep == true)
    assert(s[0] == 7 and s[-3] == 8 and next(s.none) == nil)
end
return T)");
        const LuauDataRead read = Read(self);
        ASSERT_TRUE(read.data.has_value());
        EXPECT_TRUE(read.losses.empty()) << read.losses.front().c_str();

        const String written = Write(*read.data);
        LuauData again;
        ASSERT_TRUE(Reads(StringView(written.data(), written.size()), again)) << written.c_str();
        EXPECT_EQ(Write(again), written);

        const auto made = _vm.MakeData(again);
        ASSERT_TRUE(made.has_value()) << made.error().c_str();
        const auto checked = _vm.CallMethod(self, "check", *made);
        EXPECT_TRUE(checked.has_value()) << checked.error().c_str();
    }

    TEST_F(LuauDataTest, WhatIsNoDataIsLeftOutAndNamedWithItsKeyPathAndNoMetamethodRuns) {
        const LuauRef self = Instance(R"(local T = {}
function T:make()
    local cycle = {}
    cycle.back = cycle
    local shown = setmetatable({ kept = 1 }, {
        __index = function() error("__index ran") end,
        __iter = function() error("__iter ran") end,
    })
    return { run = print, ud = newproxy(), co = coroutine.create(print), big = math.huge, nan = 0/0, cycle = cycle, shown = shown,
             items = { {}, { print } }, [1.5] = 1, [true] = 2, ["a\0b"] = 3, zero = "a\0b" }
end
return T)");
        const LuauDataRead read = Read(self);
        const LuauData& data = Require(read.data);
        // `cycle`, `items` and `shown` are tables with what could be kept of them
        ASSERT_EQ(data.entries.size(), 3u);
        // The rows past the named ones are counted
        ASSERT_EQ(read.losses.size(), kMaxLuauDataLosses + 1);
        EXPECT_TRUE(Has(read.losses.back(), "and ")) << read.losses.back().c_str();

        const LuauRef few = Instance(R"(local T = {}
function T:make() local c = {} c.back = c return { items = { {}, { print } }, cycle = c } end
return T)");
        const LuauDataRead named = Read(few);
        ASSERT_EQ(named.losses.size(), 2u);
        String all;
        for (const String& loss : named.losses) {
            all += loss + "; ";
        }
        EXPECT_TRUE(Has(all, "state.items[2][1]: a function")) << all.c_str();
        EXPECT_TRUE(Has(all, "state.cycle.back: a table that holds itself")) << all.c_str();

        const LuauRef alone = Instance("local T = {} function T:make() return print end return T");
        const LuauDataRead nothing = Read(alone);
        EXPECT_FALSE(nothing.data.has_value());
        ASSERT_EQ(nothing.losses.size(), 1u);
        EXPECT_EQ(nothing.losses.front(), "state: a function");
    }

    TEST_F(LuauDataTest, WhatIsOverALimitIsLeftOutOfAValueAndRefusedInAText) {
        const LuauRef self = Instance(Format(R"(local T = {{}}
function T:make()
    local deep = {{}}
    local at = deep
    for _ = 1, {} do at.n = {{}} at = at.n end
    local many = {{}}
    for i = 1, {} do many[i] = i end
    return {{ deep = deep, many = many, long = string.rep("x", {}) }}
end
return T)",
                                             kMaxLuauDataDepth, kMaxLuauDataEntries + 1, kMaxLuauDataTextBytes + 1));
        const LuauDataRead read = Read(self);
        String all;
        for (const String& loss : read.losses) {
            all += loss + "; ";
        }
        EXPECT_TRUE(Has(all, "a table nested too deep")) << all.c_str();
        EXPECT_TRUE(Has(all, "more entries than a dump holds")) << all.c_str();
        // What is left is within the limits, so it reads back
        const String written = Write(Require(read.data));
        LuauData again;
        EXPECT_TRUE(Reads(StringView(written.data(), written.size()), again));

        const auto wrap = [](StringView inside) { return Format(R"(<r><state type="Table"><entries>{}</entries></state></r>)", inside); };
        const auto reads = [](const String& xml) { return Reads(StringView(xml.data(), xml.size())); };
        EXPECT_TRUE(reads(wrap(R"(<entry key="a" type="Number" value="1"/><entry index="1" type="Boolean" value="true"/>)")));
        EXPECT_FALSE(reads(wrap(R"(<entry key="a" type="Number" value="1"/><entry key="a" type="Number" value="2"/>)")));
        EXPECT_FALSE(reads(wrap(R"(<entry type="Number" value="1"/>)")));
        EXPECT_FALSE(reads(wrap(R"(<entry key="a" type="Function"/>)")));
        EXPECT_FALSE(reads(wrap(R"(<entry key="a" type="Number" value="inf"/>)")));
        EXPECT_FALSE(reads(wrap(R"(<entry key="a" type="Float3" x="1" y="nan" z="0"/>)")));
        EXPECT_FALSE(reads(wrap(Format(R"(<entry key="a" type="Text" value="{}"/>)", String(kMaxLuauDataTextBytes, 'x')))));

        String tooMany;
        for (size_t i = 0; i <= kMaxLuauDataEntries; ++i) {
            tooMany += Format(R"(<entry index="{}" type="Boolean" value="true"/>)", i);
        }
        EXPECT_FALSE(reads(wrap(tooMany)));

        String deep = R"(<entry index="1" type="Boolean" value="true"/>)";
        for (size_t i = 1; i < kMaxLuauDataDepth; ++i) {
            deep = Format(R"(<entry index="1" type="Table"><entries>{}</entries></entry>)", deep);
        }
        EXPECT_TRUE(reads(wrap(deep)));
        EXPECT_FALSE(reads(wrap(Format(R"(<entry index="1" type="Table"><entries>{}</entries></entry>)", deep))));
    }

    TEST_F(LuauDataTest, MathRandomGivesTheSameNumbersAfterItsStateIsSet) {
        const LuauRef self = Instance(R"(local T = {}
function T:make() return { math.random(), math.random(10), math.random(-1000000, 1000000) } end
return T)");
        const uint64_t state = _vm.GetRandomState();
        const String drawn = Write(Require(Read(self).data));
        EXPECT_NE(Write(Require(Read(self).data)), drawn);
        _vm.SetRandomState(state);
        EXPECT_EQ(Write(Require(Read(self).data)), drawn);
        // Reading the state takes nothing from the sequence
        const uint64_t after = _vm.GetRandomState();
        EXPECT_EQ(_vm.GetRandomState(), after);
    }

}  // namespace BECore::Tests
