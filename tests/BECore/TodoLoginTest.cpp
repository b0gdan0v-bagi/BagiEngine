#include <BECore/Control/JsonTape.h>
#include <BECore/Control/JsonView.h>
#include <BECore/Control/JsonViewOps.h>
#include <BECore/File/File.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Widgets/Todo/TodoLogin.h>
#ifndef _WIN32
#include <sys/stat.h>
#endif

namespace BECore::Tests {

    namespace {

        constexpr StringView kSecret = "s3cr3t-token-value";

        bool Has(const String& text, StringView part) {
            return text.find(part.data(), 0, part.size()) != String::npos;
        }

        TodoLogin MakeLogin() {
            TodoLogin login;
            login.url = "https://todo.example.org";
            login.token = TodoSecret(String(kSecret));
            login.name = "Person";
            return login;
        }

        class TodoLoginTest : public ::testing::Test {
        protected:
            Path User() const {
                return Path(_folder.PathOf("user"));
            }

            /// A sign-in file with the text as it is, kept private as the editor keeps it
            Path PutLoginFile(StringView text) const {
                const Path file = User() / kTodoLoginFile;
                EXPECT_TRUE(WritePrivateFile(file.View(), text).has_value());
                return file;
            }

            std::expected<Optional<TodoLogin>, String> Read() const {
                return ReadTodoLogin(User());
            }

            /// The error of reading a file with @p text, which must be one and must not quote the secret
            String ReadError(StringView text) const {
                PutLoginFile(text);
                const auto read = Read();
                EXPECT_FALSE(read.has_value()) << String(text);
                if (read.has_value()) {
                    return {};
                }
                EXPECT_FALSE(Has(read.error(), kSecret)) << read.error();
                EXPECT_TRUE(Has(read.error(), kTodoLoginFile)) << read.error();
                return read.error();
            }

            TestTempFolder _folder{"BagiTodoLoginTest"};
        };

    }  // namespace

    TEST_F(TodoLoginTest, WrittenSignInIsReadBack) {
        ASSERT_TRUE(WriteTodoLogin(User(), MakeLogin()).has_value());
        const auto read = Read();
        ASSERT_TRUE(read.has_value());
        ASSERT_TRUE(read->has_value());
        EXPECT_EQ((*read)->url, "https://todo.example.org");
        EXPECT_EQ((*read)->token.Reveal(), kSecret);
        EXPECT_EQ((*read)->name, "Person");
        EXPECT_TRUE((*read)->extra.Empty());
    }

    TEST_F(TodoLoginTest, TheFileIsPrivate) {
        ASSERT_TRUE(WriteTodoLogin(User(), MakeLogin()).has_value());
        EXPECT_TRUE(IsPrivateFile((User() / kTodoLoginFile).View()));
    }

    TEST_F(TodoLoginTest, UnknownKeysAreKeptAndWrittenBack) {
        PutLoginFile(R"({"url": "https://todo.example.org", "token": "abc", "name": "P", "future": {"b": 1, "a": [true]}})");
        auto read = Read();
        ASSERT_TRUE(read.has_value() && read->has_value());
        read->value().name = "Q";
        ASSERT_TRUE(WriteTodoLogin(User(), **read).has_value());

        const auto text = ReadTextFile((User() / kTodoLoginFile).View());
        ASSERT_TRUE(text.has_value());
        JsonTape tape;
        ASSERT_TRUE(tape.Parse(*text).has_value());
        const JsonView root(tape, 0);
        JsonTape expected;
        ASSERT_TRUE(expected.Parse(R"({"b": 1, "a": [true]})").has_value());
        EXPECT_TRUE(JsonEquals(*root.Find("future"), JsonView(expected, 0)));
        EXPECT_EQ(root.Find("name")->Raw(), "\"Q\"");
        EXPECT_EQ(root.Find("token")->Raw(), "\"abc\"");
    }

    TEST_F(TodoLoginTest, ByteOrderMarkAndMissingNameAreFine) {
        PutLoginFile("\xEF\xBB\xBF{\"url\": \"https://todo.example.org/\", \"token\": \"abc\"}");
        const auto read = Read();
        ASSERT_TRUE(read.has_value() && read->has_value());
        EXPECT_EQ((*read)->url, "https://todo.example.org");
        EXPECT_TRUE((*read)->name.empty());
    }

    TEST_F(TodoLoginTest, NoFolderOrNoFileIsNoSignIn) {
        const auto none = Read();
        ASSERT_TRUE(none.has_value());
        EXPECT_FALSE(none->has_value());

        const auto noFolder = ReadTodoLogin(Path());
        ASSERT_TRUE(noFolder.has_value());
        EXPECT_FALSE(noFolder->has_value());
    }

    TEST_F(TodoLoginTest, AFileOthersCanReadIsRefusedByName) {
#ifdef _WIN32
        GTEST_SKIP() << "Windows has no file mode to ask: the file takes the rights of the user's folder";
#else
        const Path file = PutLoginFile(Format(R"({{"url": "https://todo.example.org", "token": "{}"}})", kSecret));
        ASSERT_EQ(::chmod(String(file.View()).c_str(), 0644), 0);
        const auto read = Read();
        ASSERT_FALSE(read.has_value());
        EXPECT_TRUE(Has(read.error(), kTodoLoginFile));
        EXPECT_FALSE(Has(read.error(), kSecret));
#endif
    }

    TEST_F(TodoLoginTest, AnUnusableFileIsAnErrorThatNeverQuotesTheToken) {
        const String token = Format("\"{}\"", kSecret);
        EXPECT_FALSE(ReadError("not json").empty());
        EXPECT_FALSE(ReadError("[1]").empty());
        EXPECT_FALSE(ReadError(Format(R"({{"token": {}}})", token)).empty());
        EXPECT_FALSE(ReadError(Format(R"({{"url": 5, "token": {}}})", token)).empty());
        EXPECT_FALSE(ReadError(R"({"url": "https://todo.example.org"})").empty());
        EXPECT_FALSE(ReadError(R"({"url": "https://todo.example.org", "token": 7})").empty());
        EXPECT_FALSE(ReadError(R"({"url": "https://todo.example.org", "token": ""})").empty());
        EXPECT_FALSE(ReadError(Format(R"({{"url": "https://todo.example.org", "token": {}, "name": 3}})", token)).empty());
        EXPECT_FALSE(ReadError(Format(R"({{"url": "http://todo.example.org", "token": {}}})", token)).empty());
        EXPECT_FALSE(ReadError(Format(R"({{"url": "https://todo.example.org/api", "token": {}}})", token)).empty());
        EXPECT_FALSE(ReadError(R"({"url": "https://todo.example.org", "token": "has space"})").empty());
        EXPECT_FALSE(ReadError(R"({"url": "https://todo.example.org", "token": "line\nbreak"})").empty());
        EXPECT_TRUE(Has(ReadError(Format(R"({{"url": "https://[::1]:9000", "token": {}}})", token)), kTodoIpv6Refusal));
    }

    TEST_F(TodoLoginTest, WritingRefusesWhatReadingRefuses) {
        TodoLogin login = MakeLogin();
        login.url = "http://todo.example.org";
        EXPECT_FALSE(WriteTodoLogin(User(), login).has_value());
        login = MakeLogin();
        login.token = TodoSecret("two words");
        EXPECT_FALSE(WriteTodoLogin(User(), login).has_value());
        login.token = TodoSecret();
        EXPECT_FALSE(WriteTodoLogin(User(), login).has_value());
        EXPECT_FALSE(WriteTodoLogin(Path(), MakeLogin()).has_value());
        EXPECT_FALSE(GetFileInfo((User() / kTodoLoginFile).View()).has_value());
    }

    TEST_F(TodoLoginTest, AddressRuleIsTheCliOnes) {
        const auto accepted = [](StringView url) {
            const auto checked = CheckTodoAddress(url);
            EXPECT_TRUE(checked.has_value()) << String(url);
            return checked.value_or(String());
        };
        EXPECT_EQ(accepted("https://todo.example.org"), "https://todo.example.org");
        EXPECT_EQ(accepted("  HTTPS://Todo.Example.org:8443//  "), "https://todo.example.org:8443");
        EXPECT_EQ(accepted("http://localhost"), "http://localhost");
        EXPECT_EQ(accepted("http://127.0.0.1:8000/"), "http://127.0.0.1:8000");
        EXPECT_EQ(accepted("https://My_Store.example.org:65535"), "https://my_store.example.org:65535");

        for (const StringView bad : {"",
                                     "todo.example.org",
                                     "ftp://todo.example.org",
                                     "http://todo.example.org",
                                     "http://localhost.example.org",
                                     "http://127.0.0.1.evil.org",
                                     "http://[::1]",
                                     "https://[::1]:9000",
                                     "https://",
                                     "https:///path",
                                     "https://todo.example.org/api",
                                     "https://todo.example.org?x=1",
                                     "https://todo.example.org#x",
                                     "https://user@todo.example.org",
                                     "https://user:pass@todo.example.org",
                                     "https://todo.example.org:0",
                                     "https://todo.example.org:99999",
                                     "https://todo.example.org:65536",
                                     "https://todo.example.org:abc",
                                     "https://todo.example.org:",
                                     "https://todo example.org",
                                     "https://todo.example.org\\@evil.org",
                                     "https://[::1",
                                     "https://[xyz]"}) {
            EXPECT_FALSE(CheckTodoAddress(bad).has_value()) << String(bad);
        }
    }

    TEST_F(TodoLoginTest, FormattedSignInNeverHoldsTheToken) {
        const TodoLogin login = MakeLogin();
        const String secret = Format("{}", login.token);
        EXPECT_EQ(secret, "<token>");
        const String whole = Format("{}", login);
        EXPECT_FALSE(Has(whole, kSecret));
        EXPECT_TRUE(Has(whole, "<token>"));
        EXPECT_TRUE(Has(whole, "https://todo.example.org"));
    }

    TEST_F(TodoLoginTest, TheCliFileIsFoundThroughTheEnvironmentVariables) {
        HashMap<String, String> variables;
        const auto resolve = [&] {
            return ResolveTodoCliLoginPath([&](StringView name) -> StringView {
                const auto found = variables.find(String(name));
                return found == variables.end() ? StringView() : StringView(found->second);
            });
        };
        EXPECT_TRUE(resolve().Empty());

        variables["HOME"] = "/home/person";
        EXPECT_EQ(resolve(), Path("/home/person/.config/bagitodo/login.json"));
        variables["XDG_CONFIG_HOME"] = "/home/person/cfg";
        EXPECT_EQ(resolve(), Path("/home/person/cfg/bagitodo/login.json"));
        variables["TODO_LOGIN_FILE"] = "~/saved/login.json";
        EXPECT_EQ(resolve(), Path("/home/person/saved/login.json"));
        variables["TODO_LOGIN_FILE"] = "/tmp/other.json";
        EXPECT_EQ(resolve(), Path("/tmp/other.json"));

        variables.clear();
        variables["USERPROFILE"] = "C:/Users/person";
#ifdef _WIN32
        EXPECT_EQ(resolve(), Path("C:/Users/person/.config/bagitodo/login.json"));
        variables["XDG_CONFIG_HOME"] = "";
        EXPECT_EQ(resolve(), Path("C:/Users/person/.config/bagitodo/login.json"));
        // As `Path.home()` of the CLI: a `HOME` that a Unix-like shell added does not count
        variables["HOME"] = "/home/person";
        EXPECT_EQ(resolve(), Path("C:/Users/person/.config/bagitodo/login.json"));
#else
        EXPECT_TRUE(resolve().Empty());
        variables["XDG_CONFIG_HOME"] = "";
        EXPECT_TRUE(resolve().Empty());
#endif
    }

    TEST_F(TodoLoginTest, ImportReadsTheCliFileAndWritesNothing) {
        const String cli = _folder.Write("cli/login.json", Format(R"({{"url": "https://todo.example.org/", "token": "{}", "name": "Person", "other": 1}})", kSecret));
        const auto imported = ImportTodoCliLogin(Path(cli));
        ASSERT_TRUE(imported.has_value());
        ASSERT_TRUE(imported->has_value());
        const TodoLogin& login = **imported;
        EXPECT_EQ(login.url, "https://todo.example.org");
        EXPECT_EQ(login.token.Reveal(), kSecret);
        EXPECT_EQ(login.name, "Person");
        EXPECT_TRUE(login.extra.Empty());
        EXPECT_FALSE(GetFileInfo((User() / kTodoLoginFile).View()).has_value());
    }

    TEST_F(TodoLoginTest, ImportOfAMissingFileIsNoLoginAndOfABadOneAnErrorWithoutTheToken) {
        const auto missing = ImportTodoCliLogin(Path(_folder.PathOf("cli/nothing.json")));
        ASSERT_TRUE(missing.has_value()) << "no file is no error: the person has not used todo.py";
        EXPECT_FALSE(missing->has_value());

        const String remote = _folder.Write("cli/remote.json", Format(R"({{"url": "http://todo.example.org", "token": "{}"}})", kSecret));
        const auto refused = ImportTodoCliLogin(Path(remote));
        ASSERT_FALSE(refused.has_value());
        EXPECT_FALSE(Has(refused.error(), kSecret));

        const String ipv6 = _folder.Write("cli/ipv6.json", Format(R"({{"url": "https://[::1]:9000", "token": "{}"}})", kSecret));
        const auto unreachable = ImportTodoCliLogin(Path(ipv6));
        ASSERT_FALSE(unreachable.has_value());
        EXPECT_FALSE(Has(unreachable.error(), kSecret));

        const String bad = _folder.Write("cli/bad.json", "{");
        EXPECT_FALSE(ImportTodoCliLogin(Path(bad)).has_value());
    }

}  // namespace BECore::Tests
