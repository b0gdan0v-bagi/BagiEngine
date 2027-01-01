// The sandbox of a LuauVm (src/Modules/LuauHost/CLAUDE.md, "The sandbox"): what a script can name, that it cannot change it, and that nothing of
// the library or of `print` can run unbounded.

#include <BECore/Logger/LogEvent.h>
#include <BECore/Memory/FrameArena.h>
#include <BECore/ScriptSceneFixture.h>
#include <BECore/ScriptTestTypes.h>
#include <BECore/Scripting/ScriptHost.h>
#include <Common/LogRecorder.h>
#include <Common/MountedFolderTest.h>
#include <Common/Printers.h>
#include <LuauHost/LuauVm.h>
#include <LuauHost/ScriptSystem.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    using namespace ScriptTestData;

    namespace {

        /// What a script can name. A Luau update that adds a global or a member fails here until someone has judged it: no file, no
        /// network, no process, and no work without a safepoint that the memory cap does not bound
        constexpr StringView kNames = R"(
            local expected = {
                _G = "", _VERSION = "", assert = "", error = "", gcinfo = "", getfenv = "", getmetatable = "", ipairs = "", newproxy = "",
                next = "", pairs = "", pcall = "", print = "", rawequal = "", rawget = "", rawlen = "", rawset = "", select = "", setfenv = "",
                setmetatable = "", tonumber = "", tostring = "", type = "", typeof = "", unpack = "", warn = "", xpcall = "",
                bagi = "audio charts get quality root set sheet store takeBack theme turn vars",
                ["bagi.audio"] = "muted setMuted setVolume volume",
                ["bagi.charts"] = "add cell clear grid limit",
                ["bagi.quality"] = "get set",
                ["bagi.sheet"] = "check get",
                ["bagi.store"] = "clear get set",
                ["bagi.theme"] = "get set",
                ["bagi.turn"] = "about mul of",
                ["bagi.vars"] = "get set",
                input = "axis captureCursor down releaseCursor",
                bit32 = "arshift band bnot bor btest bxor byteswap countlz countrz extract lrotate lshift replace rrotate rshift",
                buffer = "copy create fill fromstring len readbits readf32 readf64 readi16 readi32 readi8 readstring readu16 readu32 readu8 tostring writebits writef32 writef64 writei16 writei32 writei8 writestring writeu16 writeu32 writeu8",
                coroutine = "close create finally isyieldable resume running status wrap yield",
                debug = "info traceback",
                math = "abs acos asin atan atan2 ceil clamp cos cosh deg e exp floor fmod frexp huge isfinite isinf isnan ldexp lerp log log10 map max min modf nan noise phi pi pow rad random randomseed round sign sin sinh sqrt sqrt2 tan tanh tau",
                os = "clock date difftime time",
                string = "byte char find format gmatch gsub len lower match pack packsize rep reverse split sub unpack upper",
                table = "clear clone concat create find foreach foreachi freeze getn insert isfrozen maxn move pack remove sort unpack",
                utf8 = "char charpattern codepoint codes len offset",
                vector = "abs angle ceil clamp create cross dot floor lerp magnitude max min normalize one sign zero",
            }
            local builtins = getmetatable(getfenv(0)).__index
            local differences = {}
            local seen = {}
            local function check(name, value)
                seen[name] = true
                local members = {}
                if type(value) == "table" and name ~= "_G" then
                    for member, inner in pairs(value) do
                        table.insert(members, member)
                        if name == "bagi" and type(inner) == "table" then check(name .. "." .. member, inner) end
                    end
                    table.sort(members)
                end
                local listed = table.concat(members, " ")
                if expected[name] ~= listed then
                    table.insert(differences, name .. " = '" .. listed .. "'")
                end
            end
            for name, value in pairs(builtins) do check(name, value) end
            for name in pairs(expected) do
                if not seen[name] then table.insert(differences, name .. " is gone") end
            end
            assert(#differences == 0, table.concat(differences, "; "))
        )";

        class LuauSandboxTest : public ::testing::Test {
        protected:
            LuauSandboxTest() {
                _roots.Register("shop", ControlRoot{[this] { return TypedRef::Of(_shop); }, false});
            }

            void Run(StringView source) {
                const auto result = _vm.Run("script", source);
                EXPECT_TRUE(result.has_value()) << result.error().c_str();
            }

            ScriptWorkshop _shop;
            ControlRoots _roots;
            ScriptHost _host{_roots};
            LuauVm _vm{_host};
        };

        class LuauSandboxSceneTest : public ScriptSceneTest {
        protected:
            LuauSandboxSceneTest() : ScriptSceneTest("luaunames") {}
        };

        class LuauScriptFileTest : public MountedFolderTest {
        protected:
            LuauScriptFileTest() : MountedFolderTest("luausandbox") {}
        };

    }  // namespace

    TEST_F(LuauSandboxTest, AScriptNamesOnlyWhatIsListed) {
        Run(kNames);
    }

    // A script cannot enumerate the members of a node, so a new one of those does not fail here
    TEST_F(LuauSandboxSceneTest, AnInstanceHoldsTheListedMethodsAndItsNodeTheListedMembers) {
        WriteScript("names.luau", R"(
function S:start()
    local methods = {}
    for name in pairs(self) do table.insert(methods, name) end
    table.sort(methods)
    self:note(table.concat(methods, " "))
    local node = self:node()
    local members = { call = "function", callScript = "function", children = "function", component = "function", element = "function",
        exists = "function", node = "function", parent = "function", remove = "function", worldPosition = "function",
        name = "string", layer = "number", visible = "boolean" }
    for name, kind in members do assert(type(node[name]) == kind, name) end
end)");
        Load(ScriptNode("Actor", "names.luau"));

        Frame();

        EXPECT_EQ(Script("Actor")._error, "");
        EXPECT_EQ(TakeNotes(), "clone component element emit find listen node on sceneSystem spawn");
    }

    TEST_F(LuauSandboxTest, AScriptChangesNoBuiltin) {
        Run(R"(
            local builtins = getmetatable(getfenv(0)).__index
            local function refused(write) assert(not pcall(write), "a builtin was changed") end
            refused(function() string.find = nil end)
            refused(function() math.pi = 3 end)
            refused(function() bagi.root = nil end)
            refused(function() bagi.store.set = nil end)
            refused(function() bagi.store.mine = 1 end)
            refused(function() bagi.vars.set = nil end)
            refused(function() bagi.vars.mine = 1 end)
            refused(function() bagi.audio.setVolume = nil end)
            refused(function() bagi.theme.set = nil end)
            refused(function() bagi.quality.set = nil end)
            refused(function() bagi.turn.of = nil end)
            refused(function() bagi.sheet.get = nil end)
            refused(function() bagi.charts.add = nil end)
            refused(function() bagi.charts.cell = nil end)
            refused(function() bagi.charts.mine = 1 end)
            refused(function() input.down = nil end)
            refused(function() rawset(table, "mine", 1) end)
            refused(function() setmetatable(string, {}) end)
            refused(function() getmetatable("").__index = {} end)
            refused(function() builtins.print = nil end)
            refused(function() _G.print = nil end)
            refused(function() getmetatable(getfenv(0)).__index = {} end)
        )");
    }

    TEST_F(LuauSandboxTest, AScriptDoesNotReplaceTheGlobalsOfTheVm) {
        for (const StringView source : {StringView("setfenv(0, {})"), StringView("setfenv('0', {})")}) {
            const auto result = _vm.Run("script", source);
            ASSERT_FALSE(result.has_value()) << source.data();
            EXPECT_NE(result.error().find("level 0"), String::npos) << result.error().c_str();
        }

        const auto loaded = _vm.LoadClass("script", "assert(bagi ~= nil, 'bagi is gone') return {}");
        EXPECT_TRUE(loaded.has_value()) << loaded.error().c_str();
    }

    TEST_F(LuauSandboxTest, AScriptChangesTheEnvironmentOfItsOwnFunctions) {
        Run(R"(
            local function read() return value end
            setfenv(read, { value = 7 })
            assert(read() == 7)
            local function own()
                setfenv(1, { other = 2 })
                return other
            end
            assert(own() == 2)
        )");
    }

    TEST_F(LuauSandboxTest, TheChunksOfAVmShareTheGlobalsTheyWrite) {
        Run("shared = 1 function read() return shared end");
        Run("assert(read() == 1) shared = 2");
        Run("assert(read() == 2 and shared == 2)");
    }

    TEST_F(LuauSandboxTest, ASearchThatNeedsTooLongWithoutASafepointIsRefused) {
        Run(R"(
            local text, needle = string.rep("a", 1024 * 1024), string.rep("a", 512) .. "b"
            local searches = {
                function() return string.find(text, needle) end,
                function() return text:find(needle, 1, true) end,
                function() return string.split(text, needle) end,
                function() return string.match(text, needle) end,
                function() return string.gmatch(text, needle) end,
                function() return string.gsub(text, needle, "") end,
                function() return string.gsub(text, "", string.rep("%0", 512)) end,
                function()
                    local many = table.create(100000, string.rep("a", 1000) .. "b")
                    table.sort(many)
                end,
            }
            for index, search in searches do
                local ok, message = pcall(search)
                assert(not ok and string.find(message, "too much to search", 1, true), index .. ": " .. tostring(message))
            end
        )");
    }

    TEST_F(LuauSandboxTest, AFunctionOfTheLibraryIsNotCalledForEachElement) {
        Run(R"(
            assert(not pcall(table.sort, { 2, 1 }, rawequal))
            assert(not pcall(table.foreach, { 1 }, tostring))
            assert(not pcall(table.foreachi, { 1 }, tostring))
        )");
    }

    TEST_F(LuauSandboxTest, WhatIsBoundedWorksAsBefore) {
        Run(R"lua(
            local text = string.rep("abc,", 1000)
            assert(string.find(text, "c,a") == 3 and select(2, text:find("b.")) == 3)
            assert(#string.split(text, ",") == 1001 and #string.split("abc") == 1 and #string.split("ab", "") == 2)
            assert(string.match("key=value", "=(%w+)") == "value")
            assert(string.gsub("a-b", "%-", "%%") == "a%b" and select(2, string.gsub(text, "abc", "x")) == 1000)
            local words = {}
            for word in string.gmatch("one two", "%a+") do table.insert(words, word) end
            table.sort(words)
            assert(table.concat(words, " ") == "one two")
            table.sort(words, function(a, b) return a > b end)
            assert(words[1] == "two")
            local sum = 0
            table.foreach({ 1, 2 }, function(_, value) sum += value end)
            table.foreachi({ 4 }, function(_, value) sum += value end)
            assert(sum == 7)
            assert(not pcall(string.find, nil, "a") and not pcall(string.find, "a") and not pcall(table.sort, 1))
        )lua");
    }

    TEST_F(LuauSandboxTest, AFrameTakesSoManyLinesOfPrintAndEachSoLong) {
        FrameArena::Advance();
        LogRecorder log;
        Run("for i = 1, 500 do print('flood', i) end");
        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Info, {"flood"}), kMaxPrintLinesPerFrame);
        EXPECT_EQ(log.Count(LogLevel::Warning, {"dropped"}), 1u);

        FrameArena::Advance();
        // The cut falls inside a two byte character
        Run("print('long: ' .. string.rep('\\u{e9}', 10000), 'tail')");
        LogEvent::Flush();
        const Vector<String> lines = log.Messages(LogLevel::Info, {"long: "});
        ASSERT_EQ(lines.size(), 1u);
        EXPECT_EQ(lines[0].size(), kMaxPrintLineBytes - 1);
        EXPECT_EQ(lines[0].find("tail"), String::npos);
    }

    TEST_F(LuauSandboxTest, WarnWritesAWarningLineAndSharesTheLinesOfPrint) {
        FrameArena::Advance();
        LogRecorder log;
        Run("warn('no', 'door', 2) for i = 1, 500 do warn('flood') end print('late')");
        LogEvent::Flush();

        EXPECT_EQ(log.Count(LogLevel::Warning, {"no\tdoor\t2"}), 1u);
        EXPECT_EQ(log.Count(LogLevel::Warning, {"flood"}), kMaxPrintLinesPerFrame - 1);
        EXPECT_EQ(log.Count(LogLevel::Warning, {"dropped"}), 1u);
        EXPECT_EQ(log.Count(LogLevel::Info, {"late"}), 0u);
    }

    TEST_F(LuauScriptFileTest, AScriptFileOverTheSizeCapIsNotRead) {
        String text(kMaxScriptSourceBytes, ' ');
        WriteFile(_dir / "fits.luau", text);
        text.push_back(' ');
        WriteFile(_dir / "over.luau", text);

        EXPECT_TRUE(ReadScriptSource(VirtualPath("fits.luau")).has_value());
        const auto over = ReadScriptSource(VirtualPath("over.luau"));
        ASSERT_FALSE(over.has_value());
        EXPECT_NE(over.error().find("over.luau"), String::npos) << over.error().c_str();
    }

}  // namespace BECore::Tests
