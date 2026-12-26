#include <BECore/HttpTestClient.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/TempPath.h>
#include <RemoteControl/PageServer.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        /// Over what the buffers of a connection hold, so that its sending waits for the client
        constexpr uint64_t kHugeBytes = 64 * 1024 * 1024;

        class PageServerTest : public ::testing::Test {
        protected:
            void SetUp() override {
                MakeDirectory(Path(Site("sub dir")));
                WriteFile(Path(Site("index.html")), "<p>index</p>");
                WriteFile(Path(Site("app.wasm")), "wasm bytes");
                WriteFile(Path(Site("sub dir/карта 1.txt")), "a map");
                _folder.Write("secret.txt", "secret");
                const auto port = _server.Start(_folder.PathOf("site"), 0);
                ASSERT_TRUE(port.has_value()) << port.error().message.c_str();
                _port = *port;
            }

            /// The path of @p name in the served folder
            String Site(const char* name) const {
                return Format("{}/{}", _folder.PathOf("site"), name);
            }

            /// A connection that has sent its request
            Socket Ask(StringView target, StringView method = "GET") const {
                Socket client = ConnectLocal(_port);
                EXPECT_TRUE(client.SendAll(BytesOfText(Format("{} {} HTTP/1.1\r\nHost: 127.0.0.1:{}\r\n\r\n", method, target, _port))));
                return client;
            }

            String Get(StringView target, StringView method = "GET") const {
                Socket client = Ask(target, method);
                return ReadToEnd(client);
            }

            static StringView BodyOf(const String& response) {
                const size_t end = response.find("\r\n\r\n");
                return end == String::npos ? StringView() : StringView(response).substr(end + 4);
            }

            static bool HasHeader(const String& response, StringView line) {
                return response.find(Format("\r\n{}\r\n", line)) != String::npos;
            }

            TestTempFolder _folder{"page_server"};
            PageServer _server;
            uint16_t _port = 0;
        };

    }  // namespace

    TEST_F(PageServerTest, AFileComesWithItsTypeAndIsAskedForAgainByTheNextLoad) {
        const String index = Get("/");
        const String wasm = Get("/app.wasm");

        EXPECT_TRUE(HasHttpStatus(index, HttpStatus::kOk)) << index.c_str();
        EXPECT_TRUE(HasHeader(index, "Content-Type: text/html; charset=utf-8")) << index.c_str();
        EXPECT_TRUE(HasHeader(index, "Content-Length: 12")) << index.c_str();
        EXPECT_EQ(BodyOf(index), "<p>index</p>");
        EXPECT_TRUE(HasHeader(wasm, "Content-Type: application/wasm")) << wasm.c_str();
        EXPECT_TRUE(HasHeader(wasm, "Cache-Control: no-cache")) << wasm.c_str();
        EXPECT_EQ(wasm.find("no-store"), String::npos) << wasm.c_str();
        // A single-thread page needs no isolation, and the headers would stop it from being embedded
        EXPECT_EQ(wasm.find("Cross-Origin"), String::npos) << wasm.c_str();
    }

    TEST_F(PageServerTest, HeadGetsTheHeadAlone) {
        const String found = Get("/app.wasm", "HEAD");
        const String missing = Get("/none", "HEAD");

        EXPECT_TRUE(HasHttpStatus(found, HttpStatus::kOk)) << found.c_str();
        EXPECT_TRUE(HasHeader(found, "Content-Length: 10")) << found.c_str();
        EXPECT_EQ(BodyOf(found), "");
        EXPECT_TRUE(HasHttpStatus(missing, HttpStatus::kNotFound)) << missing.c_str();
        EXPECT_EQ(BodyOf(missing), "");
    }

    TEST_F(PageServerTest, AFileOfManyPiecesArrivesWholeAndInOrder) {
        String content(1024 * 1024 + 7, '\0');
        for (size_t i = 0; i < content.size(); ++i) {
            content[i] = static_cast<char>(i % 251);
        }
        WriteFile(Path(Site("project.data")), content);

        const String response = Get("/project.data");

        EXPECT_TRUE(HasHeader(response, Format("Content-Length: {}", content.size())));
        EXPECT_TRUE(BodyOf(response) == StringView(content));
    }

    TEST_F(PageServerTest, AnEncodedNameAndAQueryFindTheFile) {
        const String response = Get("/sub%20dir/%D0%BA%D0%B0%D1%80%D1%82%D0%B0%201.txt?v=2/..");

        EXPECT_TRUE(HasHttpStatus(response, HttpStatus::kOk)) << response.c_str();
        EXPECT_EQ(BodyOf(response), "a map");
    }

    TEST_F(PageServerTest, ATargetThatCouldNameSomethingElseThanItSpellsIsNoPath) {
        EXPECT_EQ(PagePathOfTarget("/"), Optional<String>(String("index.html")));
        EXPECT_EQ(PagePathOfTarget("/?a=b"), Optional<String>(String("index.html")));
        EXPECT_EQ(PagePathOfTarget("/a/b%2E.js?x"), Optional<String>(String("a/b..js")));
        for (const StringView target : {"",
                                        "*",
                                        "index.html",
                                        "http://127.0.0.1/index.html",
                                        "//index.html",
                                        "/a//b",
                                        "/a/",
                                        "/.",
                                        "/a/..",
                                        "/%2e%2e/secret.txt",
                                        "/a/%2E/b",
                                        "/..%2fsecret.txt",
                                        "/a%2Fb",
                                        "/..%5csecret.txt",
                                        "/a\\b",
                                        "/%00",
                                        "/index.html%00",
                                        "/bad%zz",
                                        "/cut%2",
                                        "/cut%",
                                        "/sign%-1"}) {
            EXPECT_EQ(PagePathOfTarget(target), std::nullopt) << target.data();
        }
    }

    TEST_F(PageServerTest, NothingOutsideTheFolderIsServed) {
        CreateSymlink(Path(Site("out.txt")), Path(_folder.PathOf("secret.txt")));
        CreateSymlink(Path(Site("up")), Path(_folder.PathOf(".")));
        CreateSymlink(Path(Site("alias.html")), Path(Site("index.html")));

        for (const StringView target : {"/../secret.txt", "/%2e%2e/secret.txt", "/out.txt", "/up/secret.txt", "/sub%20dir", "/none"}) {
            const String response = Get(target);
            EXPECT_TRUE(HasHttpStatus(response, HttpStatus::kNotFound)) << target.data() << ": " << response.c_str();
            EXPECT_EQ(response.find("secret"), String::npos) << target.data();
        }
        // A link that stays inside is a file like any other
        EXPECT_EQ(BodyOf(Get("/alias.html")), "<p>index</p>");
    }

    TEST_F(PageServerTest, ADownloadThatWaitsHoldsNoOtherRequest) {
        ResizeFile(Path(Site("index.html")), kHugeBytes);
        Socket slow = Ask("/");
        Array<uint8_t, 1024> start;
        ASSERT_TRUE(slow.Receive(Span<uint8_t>(start.data(), start.size())).has_value());

        Socket first = Ask("/app.wasm");
        Socket second = Ask("/app.wasm");

        EXPECT_EQ(BodyOf(ReadToEnd(second)), "wasm bytes");
        EXPECT_EQ(BodyOf(ReadToEnd(first)), "wasm bytes");
    }

    TEST_F(PageServerTest, StopCutsADownloadAndTheServerCanStartAgain) {
        ResizeFile(Path(Site("index.html")), kHugeBytes);
        Socket slow = Ask("/");
        Array<uint8_t, 1024> start;
        ASSERT_TRUE(slow.Receive(Span<uint8_t>(start.data(), start.size())).has_value());

        _server.Stop();

        EXPECT_FALSE(_server.IsRunning());
        EXPECT_EQ(_server.GetPort(), 0);
        EXPECT_LT(ReadToEnd(slow).size(), kHugeBytes);

        const auto again = _server.Start(_folder.PathOf("site"), 0);
        ASSERT_TRUE(again.has_value()) << again.error().message.c_str();
        _port = *again;
        EXPECT_EQ(BodyOf(Get("/app.wasm")), "wasm bytes");
    }

    TEST_F(PageServerTest, AStartThatCannotServeSaysWhy) {
        PageServer other;

        const auto missing = other.Start(_folder.PathOf("nothing"), 0);
        const auto file = other.Start(_folder.PathOf("secret.txt"), 0);
        const auto running = _server.Start(_folder.PathOf("site"), 0);

        ASSERT_FALSE(missing.has_value());
        EXPECT_EQ(missing.error().code, RemoteControlErrors::kNoFolder);
        ASSERT_FALSE(file.has_value());
        EXPECT_EQ(file.error().code, RemoteControlErrors::kNoFolder);
        ASSERT_FALSE(running.has_value());
        EXPECT_FALSE(other.IsRunning());
    }

}  // namespace BECore::Tests
