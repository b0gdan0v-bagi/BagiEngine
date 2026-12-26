// The script files and the script log over the control API (LuauHost/ScriptControl); `script_reload` is in ScriptReloadTest.cpp

#include <BECore/Control/ControlBuiltins.h>
#include <BECore/Control/ControlLog.h>
#include <BECore/Control/ControlService.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/Logger/LogEvent.h>
#include <BECore/Logger/LogSite.h>
#include <BECore/Logger/Logger.h>
#include <BECore/ScriptSceneFixture.h>
#include <Common/ControlTestSupport.h>
#include <Common/EngineEnvironment.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <LuauHost/ScriptControl.h>
#include <LuauHost/ScriptLog.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        /// Just over what `script_write` takes
        constexpr size_t kOverTextLimit = 64 * 1024 + 1;
        /// Over what a script path may be
        constexpr size_t kOverPathLimit = 300;

        String Params(StringView path) {
            String text;
            JsonWriter writer(text);
            writer.BeginObject();
            writer.Member("path", path);
            writer.EndObject();
            return text;
        }

        String Params(StringView path, StringView source) {
            String text;
            JsonWriter writer(text);
            writer.BeginObject();
            writer.Member("path", path);
            writer.Member("text", source);
            writer.EndObject();
            return text;
        }

        String Params(StringView path, StringView source, StringView old) {
            String text;
            JsonWriter writer(text);
            writer.BeginObject();
            writer.Member("path", path);
            writer.Member("text", source);
            writer.Member("old", old);
            writer.EndObject();
            return text;
        }

        /// Over a file system of its own, whose one root is a temporary folder
        class ScriptFilesControlTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                _base = AbsoluteNormalPath(TestTempDirectory("script_files"));
                MakeEmptyDirectory(_base);
                MakeDirectory(_base / "root" / "assets");
            }

            void TearDown() override {
                RemoveDirectory(_base);
            }

            /// With the content overlay when @p overlay. Use through ASSERT_NO_FATAL_FAILURE
            void Start(bool overlay = false) {
                _files.AddContentRoot(_base / "root");
                if (overlay) {
                    ASSERT_TRUE(_files.SetContentOverlay(_base / "overlay"));
                }
                _files.Initialize();
                RegisterScriptControl(_service, _files);
            }

            ControlReply Call(StringView method, StringView params = {}) {
                return CallControlText(_service, 1, method, params);
            }

            ControlReply Write(StringView path, StringView source) {
                return Call("script_write", Params(path, source));
            }

            ControlReply Change(StringView path, StringView old, StringView piece) {
                return Call("script_write", Params(path, piece, old));
            }

            String TextOf(StringView path) {
                return StringOf(Call("script_read", Params(path)).Result(), "text");
            }

            String Listed() {
                return RawOf(Call("script_list").Result(), "scripts");
            }

            /// How many files the temporary folder holds, at any depth
            size_t FileCount() {
                size_t count = 0;
                const auto walked = WalkDirectory(_base.View(), WalkMode::Tree, [&count](StringView, FileKind kind) {
                    count += kind == FileKind::File ? 1 : 0;
                    return true;
                });
                EXPECT_TRUE(walked);
                return count;
            }

            ControlService _service;
            FileSystem _files;
            Path _base;
        };

        /// Scripts of a scene in a temporary layer on top of the engine's `assets`, where a client may write them
        class ScriptControlTest : public ScriptSceneTest {
        protected:
            ScriptControlTest() : ScriptSceneTest("assets") {}

            void SetUp() override {
                _engineLayers = CoreManager::GetFileSystem().GetMountLayers(MountPoints::assets);
                ScriptSceneTest::SetUp();
                RegisterScriptControl(_service);
            }

            // The fixture unmounts the whole mount point, the engine's layers with it
            void TearDown() override {
                EngineEnvironment::UseSceneManager({});
                ScriptSceneTest::TearDown();
                for (const Path& layer : _engineLayers) {
                    EXPECT_TRUE(CoreManager::GetFileSystem().Mount(MountPoints::assets, layer));
                }
            }

            ControlReply Call(StringView method, StringView params = {}) {
                return CallControlText(_service, 1, method, params);
            }

            Vector<Path> _engineLayers;
            ControlService _service;
        };

        /// The rows of a `script_reload` answer
        Vector<JsonView> ReloadRows(const ControlReply& reply) {
            Vector<JsonView> rows;
            for (const JsonView row : MemberOf(reply.Result(), "scripts").Items()) {
                rows.push_back(row);
            }
            return rows;
        }

        /// The lines of a `script_log` answer as `level message`
        Vector<String> LinesOf(const ControlReply& reply) {
            Vector<String> lines;
            for (const JsonView line : MemberOf(reply.Result(), "lines").Items()) {
                lines.push_back(Format("{} {}", StringOf(line, "level"), StringOf(line, "message")));
            }
            return lines;
        }

        /// The rows of a list of a `script_profile` answer, each as its @p keys joined by spaces
        Vector<String> ProfileRows(const ControlReply& reply, StringView list, std::initializer_list<StringView> keys) {
            Vector<String> rows;
            for (const JsonView row : MemberOf(reply.Result(), list).Items()) {
                String text;
                for (const StringView key : keys) {
                    text += text.empty() ? "" : " ";
                    text += RawOf(row, key);
                }
                rows.push_back(std::move(text));
            }
            return rows;
        }

    }  // namespace

    // The text itself is ScriptGuideTest.cpp's: here the method over the program's own registry
    TEST_F(ScriptFilesControlTest, TheGuideIsTheIndexOfThisProgramsApiOrOneOfItsTypes) {
        ASSERT_NO_FATAL_FAILURE(Start());

        const ControlReply index = Call("script_guide");
        ASSERT_TRUE(index.IsOk()) << index.ErrorMessage().c_str();
        const String listed = StringOf(index.Result(), "text");
        EXPECT_NE(listed.find("\n- ScriptComponent: script, values, warning, error\n"), String::npos) << listed.c_str();
        // The names of the map of this program, from the engine's InputActions config
        EXPECT_NE(listed.find("\nActions: Jump\nAxes: MoveX, MoveY, LookX, LookY\n"), String::npos) << listed.c_str();
        EXPECT_EQ(StringOf(Call("script_guide", R"({"type":""})").Result(), "text"), listed);
        // The elements of a canvas are reached through what the index says of them
        EXPECT_NE(listed.find("\n- UITextComponent: text, "), String::npos) << listed.c_str();
        const String element = StringOf(Call("script_guide", R"({"type":"UIElement"})").Result(), "text");
        EXPECT_NE(element.find("---@class UIElement\n"), String::npos) << element.c_str();

        const String type = StringOf(Call("script_guide", R"({"type":"ScriptComponent"})").Result(), "text");
        EXPECT_NE(type.find("---@class ScriptComponent : IComponent\n"), String::npos) << type.c_str();

        EXPECT_EQ(Call("script_guide", R"({"type":"Nothing"})").ErrorCode(), "unknown_type");
        EXPECT_EQ(Call("script_guide", R"({"type":7})").ErrorCode(), "invalid_params");
    }

    TEST_F(ScriptFilesControlTest, AWrittenScriptIsReadBackAndListedWithItsNewFolders) {
        ASSERT_NO_FATAL_FAILURE(Start());
        constexpr StringView kSource = "-- \"quoted\"\nreturn {}\n";
        const Path file = _base / "root" / "assets" / "scripts" / "deep" / "b.luau";

        const ControlReply first = Write("assets/scripts/deep/b.luau", kSource);

        ASSERT_TRUE(first.IsOk()) << first.ErrorMessage().c_str();
        EXPECT_EQ(BoolOf(first.Result(), "created"), Optional<bool>(true));
        EXPECT_EQ(BoolOf(first.Result(), "swapped"), Optional<bool>(false));
        EXPECT_EQ(StringOf(first.Result(), "error"), "");
        EXPECT_EQ(StringOf(first.Result(), "file"), String(file.View()));
        EXPECT_EQ(ReadFile(file), String(kSource));
        EXPECT_EQ(TextOf("assets/scripts/deep/b.luau"), String(kSource));

        EXPECT_EQ(BoolOf(Write("assets/scripts/deep/b.luau", "return {}").Result(), "created"), Optional<bool>(false));
        EXPECT_EQ(TextOf("assets/scripts/deep/b.luau"), "return {}");

        ASSERT_TRUE(Write("assets/a.luau", "return {}").IsOk());
        WriteFile(_base / "root" / "assets" / "notes.txt", "no script");
        EXPECT_EQ(Listed(), R"(["assets/a.luau","assets/scripts/deep/b.luau"])");
    }

    TEST_F(ScriptFilesControlTest, ARefusedCallWritesNothing) {
        ASSERT_NO_FATAL_FAILURE(Start());
        const String absolute = Format("{}/root/assets/absolute.luau", _base.View());
        const String longName = Format("assets/{}.luau", String(kOverPathLimit, 'a'));
        const StringView refused[] = {"assets/../escaped.luau", "config/a.luau", "assets/a.lua", "assetsx/a.luau", "assets\\a.luau", absolute, longName};
        for (const StringView path : refused) {
            EXPECT_EQ(Write(path, "return {}").ErrorCode(), "invalid_params") << String(path).c_str();
            EXPECT_EQ(Call("script_read", Params(path)).ErrorCode(), "invalid_params") << String(path).c_str();
        }
        EXPECT_EQ(Write("assets/long.luau", String(kOverTextLimit, ' ')).ErrorCode(), "invalid_params");
        EXPECT_EQ(Call("script_write", Params("assets/none.luau")).ErrorCode(), "invalid_params");
        EXPECT_EQ(Call("script_read", Params("assets/none.luau")).ErrorCode(), "unknown_script");
        EXPECT_EQ(Call("script_log", R"({"mark":-1})").ErrorCode(), "invalid_params");

        EXPECT_EQ(FileCount(), 0u);
    }

    TEST_F(ScriptFilesControlTest, WithAContentOverlayTheFileGoesThereAndTheSourceStays) {
        const Path source = _base / "root" / "assets" / "a.luau";
        const Path copy = _base / "overlay" / "assets" / "a.luau";
        WriteFile(source, "return { 1 }");
        ASSERT_NO_FATAL_FAILURE(Start(/*overlay=*/true));

        const ControlReply reply = Write("assets/a.luau", "return { 2 }");

        ASSERT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
        EXPECT_EQ(StringOf(reply.Result(), "file"), String(copy.View()));
        EXPECT_EQ(BoolOf(reply.Result(), "created"), Optional<bool>(false));
        EXPECT_EQ(ReadFile(copy), "return { 2 }");
        EXPECT_EQ(ReadFile(source), "return { 1 }");
        EXPECT_EQ(TextOf("assets/a.luau"), "return { 2 }");

        ASSERT_TRUE(Write("assets/new.luau", "return {}").IsOk());
        EXPECT_TRUE(IsFile(_base / "overlay" / "assets" / "new.luau"));
        EXPECT_FALSE(PathExists(_base / "root" / "assets" / "new.luau"));
        // A file of both layers is one file
        EXPECT_EQ(Listed(), R"(["assets/a.luau","assets/new.luau"])");
    }

    TEST_F(ScriptFilesControlTest, AFileThatLiesInNoLayerIsLeftAloneAndTheWriteGoesIntoTheTopLayer) {
        // A root whose assets/ is made after Initialize is no layer, and ResolvePath still finds what it holds
        MakeDirectory(_base / "lower");
        _files.AddContentRoot(_base / "lower");
        ASSERT_NO_FATAL_FAILURE(Start());
        const Path outside = _base / "lower" / "assets" / "a.luau";
        const Path inside = _base / "root" / "assets" / "a.luau";
        MakeDirectory(_base / "lower" / "assets");
        WriteFile(outside, "return { 1 }");
        ASSERT_EQ(TextOf("assets/a.luau"), "return { 1 }");

        const ControlReply reply = Write("assets/a.luau", "return { 2 }");

        ASSERT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
        EXPECT_EQ(BoolOf(reply.Result(), "created"), Optional<bool>(true));
        EXPECT_EQ(StringOf(reply.Result(), "file"), String(inside.View()));
        EXPECT_EQ(ReadFile(inside), "return { 2 }");
        EXPECT_EQ(ReadFile(outside), "return { 1 }");
    }

    TEST_F(ScriptFilesControlTest, ATextThatDoesNotCompileIsWrittenAndAnsweredWithItsPlace) {
        ASSERT_NO_FATAL_FAILURE(Start());
        constexpr StringView kBroken = "local S = {}\nfunction (\n";

        const ControlReply reply = Write("assets/broken.luau", kBroken);

        ASSERT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
        const String error = StringOf(reply.Result(), "error");
        EXPECT_TRUE(StringView(error).starts_with("assets/broken.luau:2: ")) << error.c_str();
        EXPECT_EQ(TextOf("assets/broken.luau"), String(kBroken));
    }

    TEST_F(ScriptFilesControlTest, AWriteWithOldReplacesThatPieceAndKeepsTheRest) {
        ASSERT_NO_FATAL_FAILURE(Start());
        ASSERT_TRUE(Write("assets/a.luau", "local a = 1\r\nlocal b = 2\nreturn {}\n").IsOk());

        const ControlReply reply = Change("assets/a.luau", "b = 2\n", "b = 3\nlocal c = 4\n");

        ASSERT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
        EXPECT_EQ(BoolOf(reply.Result(), "created"), Optional<bool>(false));
        EXPECT_EQ(TextOf("assets/a.luau"), "local a = 1\r\nlocal b = 3\nlocal c = 4\nreturn {}\n");
        // What is written is the whole file, so it is what gets compiled
        const ControlReply broken = Change("assets/a.luau", "return {}", "return {");
        const String error = StringOf(broken.Result(), "error");
        EXPECT_TRUE(StringView(error).starts_with("assets/a.luau:")) << error.c_str();
    }

    TEST_F(ScriptFilesControlTest, AnOldThatIsNotInTheFileExactlyOnceChangesNothing) {
        ASSERT_NO_FATAL_FAILURE(Start());
        constexpr StringView kSource = "x = 1\nx = 1\n-- aaa\n";
        ASSERT_TRUE(Write("assets/a.luau", kSource).IsOk());

        const struct {
            StringView old;
            StringView count;
        } refused[] = {{"", "found 0 times"}, {"y = 1", "found 0 times"}, {"x = 1", "found 2 times"}, {"aa", "found 2 times"}};
        for (const auto& [old, count] : refused) {
            const ControlReply reply = Change("assets/a.luau", old, "z");
            EXPECT_EQ(reply.ErrorCode(), "invalid_params") << String(old).c_str();
            const String message = reply.ErrorMessage();
            EXPECT_NE(message.find(String(count)), String::npos) << message.c_str();
        }
        EXPECT_EQ(Change("assets/none.luau", "x", "z").ErrorCode(), "invalid_params");
        EXPECT_EQ(Call("script_write", R"({"path":"assets/a.luau","text":"z","old":1})").ErrorCode(), "invalid_params");
        // The limit is the file's: a piece that is within it alone makes the file too large
        EXPECT_EQ(Change("assets/a.luau", "-- aaa", String(kOverTextLimit - 1, ' ')).ErrorCode(), "invalid_params");

        EXPECT_EQ(TextOf("assets/a.luau"), String(kSource));
        EXPECT_EQ(FileCount(), 1u);
    }

    TEST_F(ScriptControlTest, AWriteReplacesTheCodeOfARunningScript) {
        WriteScript("live.luau", "function S:update() self:note('old') end");
        Load(ScriptNode("Actor", "live.luau"));
        Frame();
        EXPECT_EQ(TakeNotes(), "old");
        EngineEnvironment::UseSceneManager(_manager);

        const String next = Format("{}function S:update() self:note('new') end return S", kPrelude);
        const ControlReply written = Call("script_write", Params("assets/live.luau", next));

        ASSERT_TRUE(written.IsOk()) << written.ErrorMessage().c_str();
        EXPECT_EQ(BoolOf(written.Result(), "swapped"), Optional<bool>(true));
        Frame();
        EXPECT_EQ(TakeNotes(), "new");

        const ControlReply changed = Call("script_write", Params("assets/live.luau", "'piece'", "'new'"));
        EXPECT_EQ(BoolOf(changed.Result(), "swapped"), Optional<bool>(true));
        Frame();
        EXPECT_EQ(TakeNotes(), "piece");

        // It compiles, but its chunk fails: the old code stays and the answer says why
        const ControlReply failing = Call("script_write", Params("assets/live.luau", "error('at load')"));
        EXPECT_EQ(BoolOf(failing.Result(), "swapped"), Optional<bool>(false));
        const String error = StringOf(failing.Result(), "error");
        EXPECT_TRUE(Has(error, "assets/live.luau:1: at load")) << error.c_str();
        Frame();
        EXPECT_EQ(TakeNotes(), "piece");
    }

    TEST_F(ScriptControlTest, AScriptThatNothingStartedYetReportsItsSyntaxErrorToAReload) {
        WriteScript("broken.luau", "function S:start() end end");
        Load(ScriptNode("Actor", "broken.luau"));
        EngineEnvironment::UseSceneManager(_manager);

        const ControlReply broken = Call("script_reload", Params("assets/broken.luau"));

        ASSERT_TRUE(broken.IsOk()) << String(broken.Text()).c_str();
        const Vector<JsonView> rows = ReloadRows(broken);
        ASSERT_EQ(rows.size(), 1u);
        EXPECT_EQ(StringOf(rows[0], "path"), "assets/broken.luau");
        EXPECT_EQ(BoolOf(rows[0], "swapped"), Optional<bool>(false));
        EXPECT_TRUE(Has(StringOf(rows[0], "error"), "assets/broken.luau:2:")) << StringOf(rows[0], "error").c_str();

        WriteScript("broken.luau", "function S:start() end");
        const ControlReply mended = Call("script_reload", Params("assets/broken.luau"));
        ASSERT_TRUE(mended.IsOk()) << String(mended.Text()).c_str();
        const Vector<JsonView> mendedRows = ReloadRows(mended);
        ASSERT_EQ(mendedRows.size(), 1u);
        EXPECT_EQ(StringOf(mendedRows[0], "error"), "");

        EXPECT_EQ(Call("script_reload", Params("assets/nobody.luau")).ErrorCode(), "unknown_script");
    }

    TEST_F(ScriptControlTest, AReloadWithoutAPathListsTheUnstartedFileOncePerPathAndMissingOnesToo) {
        WriteScript("twice.luau", "function S:start() end end");
        Load(Format("{}{}{}", ScriptNode("A", "twice.luau"), ScriptNode("B", "twice.luau"), ScriptNode("C", "gone.luau")));
        EngineEnvironment::UseSceneManager(_manager);

        const ControlReply reply = Call("script_reload");

        ASSERT_TRUE(reply.IsOk()) << String(reply.Text()).c_str();
        const Vector<JsonView> rows = ReloadRows(reply);
        ASSERT_EQ(rows.size(), 2u) << String(reply.Text()).c_str();
        EXPECT_EQ(StringOf(rows[0], "path"), "assets/gone.luau");
        EXPECT_TRUE(Has(StringOf(rows[0], "error"), "there is no script file")) << StringOf(rows[0], "error").c_str();
        EXPECT_EQ(StringOf(rows[1], "path"), "assets/twice.luau");
        EXPECT_FALSE(StringOf(rows[1], "error").empty());
    }

    TEST_F(ScriptControlTest, ATextThatNoLongerUsesAStoredValueIsAnsweredWithTheNodeAndTheField) {
        constexpr StringView kDeclaresSpeed = "local S = { fields = { speed = 80 } } return S";
        WriteScript("walk.luau", "");
        Load(ScriptNode("Actor", "walk.luau"));
        EngineEnvironment::UseSceneManager(_manager);
        const ControlReply declared = Call("script_write", Params("assets/walk.luau", kDeclaresSpeed));
        Script("Actor")._values.SetEntries({{.name = "speed", .type = "number", .value = "120"}});
        EXPECT_EQ(RawOf(declared.Result(), "warnings"), "");

        // Nothing runs yet: the values are those of the edited scene
        const ControlReply renamed = Call("script_write", Params("assets/walk.luau", "local S = { fields = { pace = 80 } } return S"));
        const String warnings = RawOf(renamed.Result(), "warnings");
        EXPECT_TRUE(Has(warnings, "scene 'Main', node 'Actor': value '120' (number) of field 'speed'")) << warnings.c_str();

        Frame();
        const ControlReply reloaded = Call("script_reload");
        const Vector<JsonView> rows = ReloadRows(reloaded);
        ASSERT_EQ(rows.size(), 1u);
        EXPECT_EQ(RawOf(rows[0], "warnings"), warnings);

        // A text that is not in force says nothing about the values
        const ControlReply broken = Call("script_write", Params("assets/walk.luau", "return {"));
        EXPECT_EQ(RawOf(broken.Result(), "warnings"), "");

        const ControlReply restored = Call("script_write", Params("assets/walk.luau", kDeclaresSpeed));
        EXPECT_EQ(RawOf(restored.Result(), "warnings"), "");
    }

    TEST_F(ScriptControlTest, AWriteAnswersADeclarationThatIsNotUnderstoodWhetherANodeNamesTheFileOrNot) {
        constexpr StringView kTypo = "local S = { fields = { speed = { type = 'number', mim = 0 } } } return S";
        WriteScript("walk.luau", "");
        Load(ScriptNode("Actor", "walk.luau"));
        EngineEnvironment::UseSceneManager(_manager);

        for (const StringView path : {StringView("assets/walk.luau"), StringView("assets/nobody.luau")}) {
            const ControlReply written = Call("script_write", Params(path, kTypo));
            const String warnings = RawOf(written.Result(), "warnings");
            EXPECT_TRUE(Has(warnings, "line 1: field 'speed': a declaration takes")) << String(path).c_str() << ": " << warnings.c_str();
        }
    }

    TEST_F(ScriptControlTest, AReloadSeesEveryScriptOfANode) {
        WriteScript("walk.luau", "");
        WriteScript("broken.luau", "function S:start() end end");
        WriteScript("jump.luau", "");
        const auto more = [this](const char* script) { return Format(R"(<component type="ScriptComponent" script="{}"/>)", VirtualPath(script)); };
        Load(ScriptNode("Actor", "walk.luau", Format("{}{}", more("broken.luau"), more("jump.luau"))));
        EngineEnvironment::UseSceneManager(_manager);
        for (const IntrusivePtr<IComponent>& component : Node("Actor").GetComponents()) {
            if (ScriptComponent* const script = AsScript(*component); script != nullptr && script->_script == "assets/jump.luau") {
                script->_values.SetEntries({{.name = "height", .type = "number", .value = "2"}});
            }
        }

        const ControlReply reply = Call("script_reload");

        ASSERT_TRUE(reply.IsOk()) << String(reply.Text()).c_str();
        const Vector<JsonView> rows = ReloadRows(reply);
        ASSERT_EQ(rows.size(), 3u) << String(reply.Text()).c_str();
        EXPECT_FALSE(StringOf(rows[0], "error").empty());
        EXPECT_EQ(StringOf(rows[1], "path"), "assets/jump.luau");
        EXPECT_TRUE(Has(RawOf(rows[1], "warnings"), "node 'Actor': value '2' (number) of field 'height'")) << RawOf(rows[1], "warnings").c_str();
    }

    TEST_F(ScriptControlTest, TheLogHoldsThePrintsAndTheErrorsOfScriptsAfterAMark) {
        LOG_INFO("before the mark");
        const Optional<int64_t> mark = IntOf(Call("script_log").Result(), "next");
        ASSERT_TRUE(mark);
        WriteScript("say.luau", "function S:start() print('said') warn('careful') end function S:update() error('boom') end");
        Load(ScriptNode("Actor", "say.luau"));
        Frame();
        LOG_INFO("a line of another module");

        const ControlReply reply = Call("script_log", Format(R"({{"mark":{}}})", *mark));

        ASSERT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
        const Vector<String> lines = LinesOf(reply);
        ASSERT_EQ(lines.size(), 3u) << String(reply.Text()).c_str();
        EXPECT_EQ(lines[0], "info said");
        EXPECT_EQ(lines[1], "warning careful");
        EXPECT_TRUE(StringView(lines[2]).starts_with("error ") && Has(lines[2], "assets/say.luau:2: boom")) << lines[2].c_str();
        EXPECT_EQ(IntOf(reply.Result(), "next"), Optional<int64_t>(*mark + 3));
        EXPECT_EQ(IntOf(reply.Result(), "dropped"), Optional<int64_t>(0));
    }

    // The registration names this module's log category, so the service finds the errors of scripts
    TEST_F(ScriptControlTest, AScriptErrorStandsInTheAnswerOfTheStepAfterIt) {
        RegisterControlBuiltins(_service);
        const IntrusivePtr<ControlClient> client = _service.OpenLocalClient("agent");
        const auto step = [this, &client] {
            String reply;
            _service.Post(MakeRequestText(1, "step"), [&reply](const String& text) { reply = text; }, client);
            _service.Drain();
            _service.EndFrame();
            return reply;
        };
        // The errors that earlier tests of the process left in the log queue go to this answer
        step();
        WriteScript("bad.luau", "function S:update() print('said') error('boom') end");
        Load(ScriptNode("Actor", "bad.luau"));
        Frame();

        const String reply = step();
        const ControlReply answer(reply);
        Vector<String> messages;
        for (const JsonView message : MemberOf(answer.Result(), "scriptErrors").Items()) {
            message.ReadText(messages.emplace_back());
        }
        ASSERT_EQ(messages.size(), 1U) << reply.c_str();
        EXPECT_TRUE(Has(messages.front(), "assets/bad.luau:2: boom")) << messages.front().c_str();
    }

    TEST_F(ScriptFilesControlTest, TheLogSaysHowManyLinesItNoLongerKeeps) {
        ASSERT_NO_FATAL_FAILURE(Start());
        LogEvent::Flush();
        constexpr size_t kLost = 2;
        for (size_t i = 0; i < ScriptLog::kCapacity + kLost; ++i) {
            LogEvent::Emit(LogLevel::Debug, Format("flood {}", i), LogSite{"src/Modules/LuauHost/Flood.cpp", 1});
            LogEvent::Flush();
        }

        const ControlReply reply = Call("script_log", R"({"mark":0})");

        EXPECT_EQ(IntOf(reply.Result(), "dropped"), Optional<int64_t>(kLost));
        EXPECT_EQ(LinesOf(reply).size(), ScriptLog::kCapacity);
        EXPECT_EQ(BoolOf(reply.Result(), "truncated"), Optional<bool>());

        const ControlReply newest = Call("script_log");

        const Vector<String> lines = LinesOf(newest);
        ASSERT_EQ(lines.size(), ControlLog::kMaxLogSinceLines);
        EXPECT_EQ(lines.back(), Format("debug flood {}", ScriptLog::kCapacity + kLost - 1));
        EXPECT_EQ(IntOf(newest.Result(), "next"), IntOf(reply.Result(), "next"));
        EXPECT_EQ(IntOf(newest.Result(), "dropped"), Optional<int64_t>(kLost));
        EXPECT_EQ(BoolOf(newest.Result(), "truncated"), Optional<bool>(true));
    }

    TEST_F(ScriptControlTest, TheProfileHoldsWhatRanWhileItWasOnUntilAReset) {
        const ControlReply started = Call("script_profile", R"({"enable":true,"reset":true})");
        ASSERT_TRUE(started.IsOk()) << started.ErrorMessage().c_str();
        EXPECT_EQ(BoolOf(started.Result(), "enabled"), Optional<bool>(true));

        WriteScript("hot.luau", "local function spin() local n = 0; for i = 1, 1000 do n += i end end function S:start() end function S:update() spin() end");
        Load(ScriptNode("Actor", "hot.luau"));
        Frame();
        Frame();

        // The answer is taken before the reset
        const ControlReply ran = Call("script_profile", R"({"reset":true})");
        const Vector<String> functions = ProfileRows(ran, "functions", {"name", "path"});
        ASSERT_GE(functions.size(), 2u) << String(ran.Text()).c_str();
        EXPECT_EQ(functions.front(), R"("spin" "assets/hot.luau")") << "the hottest comes first";
        Vector<String> hooks = ProfileRows(ran, "hooks", {"path", "hook", "calls"});
        eastl::sort(hooks.begin(), hooks.end());
        ASSERT_EQ(hooks.size(), 2u) << String(ran.Text()).c_str();
        EXPECT_EQ(hooks[0], R"("assets/hot.luau" "start" 1)");
        EXPECT_EQ(hooks[1], R"("assets/hot.luau" "update" 2)");

        const ControlReply dropped = Call("script_profile");
        EXPECT_EQ(ProfileRows(dropped, "functions", {"name"}).size(), 0u);
        EXPECT_EQ(ProfileRows(dropped, "hooks", {"hook"}).size(), 0u);

        Frame();
        EXPECT_EQ(ProfileRows(Call("script_profile", R"({"limit":1})"), "functions", {"name"}).size(), 1u);

        const ControlReply off = Call("script_profile", R"({"enable":false,"reset":true})");
        EXPECT_EQ(BoolOf(off.Result(), "enabled"), Optional<bool>(false));
        Frame();
        EXPECT_EQ(ProfileRows(Call("script_profile"), "hooks", {"hook"}).size(), 0u);
    }

    TEST_F(ScriptControlTest, TheProfileRefusesAMistypedParameterAndChangesNothing) {
        for (const StringView params : {R"({"enable":1})", R"({"enable":true,"reset":"yes"})", R"({"enable":true,"limit":0})"}) {
            EXPECT_EQ(Call("script_profile", params).ErrorCode(), "invalid_params") << String(params).c_str();
        }
        EXPECT_EQ(BoolOf(Call("script_profile").Result(), "enabled"), Optional<bool>(false));
    }

}  // namespace BECore::Tests
