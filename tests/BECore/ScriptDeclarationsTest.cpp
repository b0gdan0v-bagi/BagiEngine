// What a script declares (LuauHost/ScriptDeclarations.h): the `fields` table read from source, and the one schema per script file

#include <BECore/FileSystem/FakeFileWatchBackend.h>
#include <BECore/FileSystem/FileWatcher.h>
#include <Common/MountedFolderTest.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/TestFiles.h>
#include <LuauHost/ScriptDeclarations.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        /// "name type default" of every field, one per line; the default as it would be stored
        String Fields(const Vector<ScriptFieldDecl>& fields) {
            String text;
            for (const ScriptFieldDecl& field : fields) {
                text += Format("{} {} {}\n", field.name, ScriptFieldTypeName(field.type), FormatScriptFieldValue(field.defaultValue));
            }
            return text;
        }

        /// "line: message" of every problem, one per line
        String Problems(const Vector<ScriptFieldProblem>& problems) {
            String text;
            for (const ScriptFieldProblem& problem : problems) {
                text += Format("{}: {}\n", problem.line, problem.message);
            }
            return text;
        }

        /// A problem per line of @p expected, at that line and with that text in its message
        void ExpectProblems(const Vector<ScriptFieldProblem>& problems, std::initializer_list<Pair<int32_t, const char*>> expected) {
            ASSERT_EQ(problems.size(), expected.size()) << Problems(problems).c_str();
            size_t index = 0;
            for (const auto& [line, part] : expected) {
                EXPECT_EQ(problems[index].line, line) << Problems(problems).c_str();
                EXPECT_NE(problems[index].message.find(part), String::npos) << Problems(problems).c_str();
                ++index;
            }
        }

    }  // namespace

    TEST(ScriptDeclarationsTest, ReadsEveryTypeInTheOrderOfTheSource) {
        const ScriptDeclarationSet declared = ParseScriptDeclarations(R"lua(
local Patrol = {
    fields = {
        speed = 80,
        greeting = "halt",
        loop = true,
        offset = vector.create(0, -16, 0),
        drop = -2.5,
        ["tint"] = { type = "color", default = "#ff8800" },
        range = { type = "number", default = 100, min = 0, max = 500, tooltip = "pixels" },
        push = { type = "vector", default = vector.create(1, 2) },
        note = { type = "string" },
    },
}
function Patrol:update(dt) end
return Patrol
)lua");

        ASSERT_TRUE(declared.parsed);
        ExpectProblems(declared.problems, {});
        EXPECT_EQ(Fields(declared.fields),
                  "speed number 80\ngreeting string halt\nloop boolean true\noffset vector 0,-16,0\ndrop number -2.5\ntint color #FF8800\nrange number 100\npush vector 1,2,0\nnote string \n");
        const ScriptFieldDecl& range = At(declared.fields, 6);
        EXPECT_EQ(range.min, 0.0);
        EXPECT_EQ(range.max, 500.0);
        EXPECT_EQ(range.tooltip, "pixels");
        EXPECT_FALSE(At(declared.fields, 0).min.has_value());
    }

    TEST(ScriptDeclarationsTest, AFieldThatIsNotUnderstoodIsLeftOutWithItsLine) {
        const ScriptDeclarationSet declared = ParseScriptDeclarations(R"lua(local base = 4
return {
    fields = {
        computed = base * 2,
        called = math.pi,
        ["two words"] = 1,
        update = 1,
        element = 1,
        unused = 1,
        twice = 1,
        twice = 2,
        { type = "number" },
        untyped = { default = 1 },
        odd = { type = "number", mim = 0 },
        wrong = { type = "boolean", default = 1 },
        shade = { type = "color", default = "red" },
        bounded = { type = "string", min = 0 },
        outside = { type = "number", default = 5, max = 4 },
        kept = 7,
    },
}
)lua");

        ASSERT_TRUE(declared.parsed);
        EXPECT_EQ(Fields(declared.fields), "twice number 1\nkept number 7\n");
        ExpectProblems(declared.problems, {{4, "'computed'"},
                                           {5, "'called'"},
                                           {6, "no field name"},
                                           {7, "'update'"},
                                           {8, "'element'"},
                                           {9, "'unused'"},
                                           {11, "twice"},
                                           {12, "name = value"},
                                           {13, "'type'"},
                                           {14, "'min'"},
                                           {15, "boolean"},
                                           {16, "colour"},
                                           {17, "'min'"},
                                           {18, "inside"}});
    }

    TEST(ScriptDeclarationsTest, ReadsNodeListAndChoiceFields) {
        const ScriptDeclarationSet declared = ParseScriptDeclarations(R"lua(
return {
    fields = {
        door = { type = "node", tooltip = "what opens" },
        spots = { type = "nodes" },
        mode = { type = "choice", options = { "walk", "fly" }, default = "fly" },
        side = { type = "choice", options = { "left", "right" } },
    },
}
)lua");

        ExpectProblems(declared.problems, {});
        EXPECT_EQ(Fields(declared.fields), "door node \nspots nodes \nmode choice fly\nside choice left\n");
        EXPECT_EQ(At(declared.fields, 0).tooltip, "what opens");
        EXPECT_EQ(At(declared.fields, 2).options, (Vector<String>{"walk", "fly"}));
        EXPECT_TRUE(At(declared.fields, 0).options.empty());
    }

    TEST(ScriptDeclarationsTest, ALinkMayBeDeclaredOptionalAndNothingElseMay) {
        const ScriptDeclarationSet declared = ParseScriptDeclarations(R"lua(return { fields = {
        door = { type = "node", optional = true },
        spots = { type = "nodes", optional = false },
        bare = { type = "node" },
        word = { type = "node", optional = "yes" },
        speed = { type = "number", optional = true },
    } })lua");

        EXPECT_EQ(Fields(declared.fields), "door node \nspots nodes \nbare node \n");
        EXPECT_TRUE(At(declared.fields, 0).optional);
        EXPECT_FALSE(At(declared.fields, 1).optional);
        EXPECT_FALSE(At(declared.fields, 2).optional);
        ExpectProblems(declared.problems, {{5, "'optional'"}, {6, "'optional'"}});
    }

    TEST(ScriptDeclarationsTest, ADeclarationOfALinkOrAChoiceThatIsNotUnderstoodIsLeftOut) {
        const ScriptDeclarationSet declared = ParseScriptDeclarations(R"lua(local names = { "a" }
return {
    fields = {
        door = { type = "node", default = "Level/Door" },
        spots = { type = "nodes", default = {} },
        bare = { type = "choice" },
        none = { type = "choice", options = {} },
        named = { type = "choice", options = names },
        keyed = { type = "choice", options = { walk = "walk" } },
        mixed = { type = "choice", options = { "walk", 2 } },
        twice = { type = "choice", options = { "walk", "walk" } },
        other = { type = "choice", options = { "walk" }, default = "fly" },
        flag = { type = "choice", options = { "walk" }, default = true },
        stray = { type = "string", options = { "walk" } },
    },
}
)lua");

        EXPECT_TRUE(declared.fields.empty()) << Fields(declared.fields).c_str();
        ExpectProblems(declared.problems, {{4, "no default"},
                                           {5, "no default"},
                                           {6, "'options'"},
                                           {7, "'options'"},
                                           {8, "'options'"},
                                           {9, "'options'"},
                                           {10, "'options'"},
                                           {11, "'options'"},
                                           {12, "one of its 'options'"},
                                           {13, "one of its 'options'"},
                                           {14, "of a choice field"}});
    }

    TEST(ScriptDeclarationsTest, FieldsPastTheBoundAreOneProblem) {
        String source = "return { fields = {\n";
        for (size_t i = 0; i < kMaxScriptFields + 1; ++i) {
            source += Format("f{} = {},\n", i, i);
        }
        source += "} }\n";

        const ScriptDeclarationSet declared = ParseScriptDeclarations(StringView(source));

        EXPECT_EQ(declared.fields.size(), kMaxScriptFields);
        ExpectProblems(declared.problems, {{static_cast<int32_t>(kMaxScriptFields) + 2, "at most"}});
    }

    TEST(ScriptDeclarationsTest, AScriptWithoutALiteralClassOrFieldsDeclaresNothing) {
        for (const StringView source : {"return { speed = 80 }", "local S = {} S.speed = 1 return S", "local function make() return {} end return make()", "local x = 1"}) {
            const ScriptDeclarationSet declared = ParseScriptDeclarations(source);
            EXPECT_TRUE(declared.parsed) << String(source).c_str();
            EXPECT_TRUE(declared.fields.empty()) << String(source).c_str();
            ExpectProblems(declared.problems, {});
        }
    }

    TEST(ScriptDeclarationsTest, AFieldsMemberOfAnotherShapeIsReported) {
        const ScriptDeclarationSet number = ParseScriptDeclarations("local S = { fields = 5 }\nreturn S");
        EXPECT_TRUE(number.parsed);
        EXPECT_TRUE(number.fields.empty());
        ExpectProblems(number.problems, {{1, "not a table"}});

        const ScriptDeclarationSet list = ParseScriptDeclarations("return {\n fields = {\n 'a',\n 'b' } }");
        EXPECT_TRUE(list.fields.empty());
        ExpectProblems(list.problems, {{3, "name = value"}, {4, "name = value"}});
    }

    TEST(ScriptDeclarationsTest, ASourceThatDoesNotParseHasNoFieldsAndTheLineOfTheError) {
        const ScriptDeclarationSet declared = ParseScriptDeclarations("local S = { fields = { a = 1 } }\nfunction S:update( end\nreturn S");

        EXPECT_FALSE(declared.parsed);
        EXPECT_TRUE(declared.fields.empty());
        ASSERT_FALSE(declared.problems.empty());
        EXPECT_EQ(declared.problems.front().line, 2);
    }

    class ScriptDeclarationsFileTest : public MountedFolderTest {
    protected:
        ScriptDeclarationsFileTest() : MountedFolderTest("script_declarations") {}

        void SetUp() override {
            MountedFolderTest::SetUp();
            _backend = New<FakeFileWatchBackend>();
            CoreManager::GetFileWatcher().Start(IntrusivePtr<IFileWatchBackend>(_backend));
        }

        void TearDown() override {
            CoreManager::GetFileWatcher().Stop();
            MountedFolderTest::TearDown();
        }

        void Write(StringView fields) {
            WriteFile(_dir / "a.luau", Format("return {{ fields = {{ {} }} }}\n", fields));
        }

        static IntrusivePtr<ScriptFieldSchema> Get(const String& path) {
            return ScriptDeclarations::GetInstance().Get(StringView(path));
        }

        IntrusivePtr<FakeFileWatchBackend> _backend;
    };

    TEST_F(ScriptDeclarationsFileTest, AllWhoAskForAPathShareOneSchemaThatFollowsTheFile) {
        Write("speed = 1");
        const String path = VirtualPath("a.luau");
        const IntrusivePtr<ScriptFieldSchema> first = Get(path);
        const IntrusivePtr<ScriptFieldSchema> second = Get(path);
        ASSERT_EQ(first.Get(), second.Get());
        EXPECT_EQ(Fields(first->GetFields()), "speed number 1\n");

        // Not read again for another to hold it
        Write("speed = 2");
        EXPECT_EQ(Fields(Get(path)->GetFields()), "speed number 1\n");

        ScriptDeclarations::GetInstance().Refresh(StringView(path));
        EXPECT_EQ(Fields(first->GetFields()), "speed number 2\n");

        const uint32_t revision = first->GetRevision();
        ScriptDeclarations::GetInstance().Refresh(StringView(path));
        EXPECT_EQ(first->GetRevision(), revision) << "the same text changes nothing";

        Write("speed = 3");
        _backend->Emit(_dir / "a.luau");
        CoreManager::GetFileWatcher().Update(0.0);
        CoreManager::GetFileWatcher().Update(2.0 * kFileWatchSettleSeconds);
        EXPECT_EQ(Fields(second->GetFields()), "speed number 3\n");
    }

    TEST_F(ScriptDeclarationsFileTest, AFileThatBreaksOrGoesLeavesTheFieldsItHad) {
        Write("speed = 1");
        const String path = VirtualPath("a.luau");
        const IntrusivePtr<ScriptFieldSchema> schema = Get(path);

        WriteFile(_dir / "a.luau", "return { fields = { speed = 2 }\n");
        ScriptDeclarations::GetInstance().Refresh(StringView(path));
        EXPECT_EQ(Fields(schema->GetFields()), "speed number 1\n");
        EXPECT_FALSE(schema->GetProblems().empty());

        RemoveFileIfPresent(_dir / "a.luau");
        ScriptDeclarations::GetInstance().Refresh(StringView(path));
        EXPECT_EQ(Fields(schema->GetFields()), "speed number 1\n");

        Write("jump = true");
        ScriptDeclarations::GetInstance().Refresh(StringView(path));
        EXPECT_EQ(Fields(schema->GetFields()), "jump boolean true\n");
        ExpectProblems(schema->GetProblems(), {});
    }

    TEST_F(ScriptDeclarationsFileTest, AFileThatAppearsLaterIsReadForTheNextAsker) {
        const String path = VirtualPath("a.luau");
        const IntrusivePtr<ScriptFieldSchema> schema = Get(path);
        EXPECT_TRUE(schema->GetFields().empty());

        Write("speed = 1");
        Get(path);
        EXPECT_EQ(Fields(schema->GetFields()), "speed number 1\n");
    }

}  // namespace BECore::Tests
