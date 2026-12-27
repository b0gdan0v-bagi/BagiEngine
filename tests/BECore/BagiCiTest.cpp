#include <Common/Printers.h>
#include <SDL3/SDL_platform_defines.h>
#include <SDL3/SDL_timer.h>
#include <Widgets/Projects/Builds/BagiCi.h>
#include <Widgets/Projects/Builds/BagiCiRunner.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kRow =
            R"({"id":7,"project":"Коровани","kind":"project","file":"k.zip","sha256":"ab","note":"-n","machine":"mac","madeAt":"2026-12-26T10:00:00Z","size":12,"platform":null,"engineVersion":null,"contentVersion":null})";

        BagiCiAnswer Reported(String report, int exitCode = 0) {
            return {exitCode, std::move(report), {}};
        }

        String ListOf(StringView row) {
            return Format(R"({{"ok":true,"builds":[{}],"page":null}})", row);
        }

        TEST(BagiCiTest, NameOfTheServerStaysAfterTheOptionsEnd) {
            const Vector<String> get = BuildBagiCiGet("/bin/bagi-ci", "/docs/Bagi/-x", 7, "-x");
            EXPECT_EQ(get, (Vector<String>{String("/bin/bagi-ci"), String("get"), String("--into=/docs/Bagi/-x"), String("--build=7"), String("--"), String("-x")}));
            EXPECT_EQ(BuildBagiCiList("p"), (Vector<String>{String("p"), String("builds"), String("--kind"), String("project"), String("--json")}));
        }

        TEST(BagiCiTest, VariableThatNamesNoFileMeansNoProgram) {
            EXPECT_FALSE(FindBagiCi(String("/nowhere/bagi-ci")));
            EXPECT_FALSE(FindBagiCi(String("bagi-ci")));
            EXPECT_FALSE(FindBagiCi(String()));
        }

        TEST(BagiCiTest, ListIsReadWithNullVersionsAndEscapedNames) {
            // The program escapes every name beyond ASCII
            const auto list =
                ReadBagiCiList(Reported(ListOf(R"({"id":2,"project":"\u041a\u043e","sha256":"a","note":"","machine":"m","madeAt":"t","size":1,"engineVersion":"1.2.0","contentVersion":3})")));
            ASSERT_TRUE(list.has_value());
            ASSERT_EQ(list->builds.size(), 1u);
            EXPECT_EQ(list->builds.front().project, "Ко");
            EXPECT_EQ(list->builds.front().contentVersion, Optional<uint32_t>(3u));
            const auto nulls = ReadBagiCiList(Reported(ListOf(kRow)));
            ASSERT_TRUE(nulls.has_value());
            EXPECT_TRUE(nulls->builds.front().engineVersion.empty());
            EXPECT_FALSE(nulls->builds.front().contentVersion);
        }

        TEST(BagiCiTest, ReportOfAWrongShapeIsRefusedWhole) {
            const StringView wrong[] = {
                "{",
                "[]",
                R"({"builds":[]})",
                R"({"ok":true})",
                R"({"ok":true,"builds":[1]})",
                R"({"ok":true,"builds":[{"id":"7"}]})",
                R"({"ok":true,"builds":[{"id":0,"project":"p","sha256":"","note":"","machine":"","madeAt":"","size":1}]})",
                R"({"ok":true,"builds":[{"id":1,"project":"","sha256":"","note":"","machine":"","madeAt":"","size":1}]})",
                R"({"ok":true,"builds":[{"id":1,"project":"p","sha256":"","note":"","machine":"","madeAt":"","size":1,"contentVersion":-1}]})",
            };
            for (const StringView text : wrong) {
                const auto list = ReadBagiCiList(Reported(String(text)));
                ASSERT_FALSE(list.has_value()) << String(text).c_str();
                EXPECT_FALSE(list.error().empty());
            }
        }

        TEST(BagiCiTest, FailureSaysWhyFromTheReportOrTheLastErrorLine) {
            const auto refused = ReadBagiCiList(Reported(R"({"ok":false,"error":"not signed\nin","builds":[]})", 1));
            ASSERT_FALSE(refused.has_value());
            EXPECT_EQ(refused.error(), "not signed in");

            const auto crashed = ReadBagiCiFetched({2, String(), String("usage\nbagi-ci: no token\r\n\n")});
            ASSERT_FALSE(crashed.has_value());
            EXPECT_EQ(crashed.error(), "bagi-ci: no token");

            const auto silent = ReadBagiCiFetched({2, String(), String()});
            ASSERT_FALSE(silent.has_value());
            EXPECT_FALSE(silent.error().empty());
        }

        TEST(BagiCiTest, FetchedFolderAndBuildAreRead) {
            const auto fetched = ReadBagiCiFetched(Reported(Format(R"({{"ok":true,"folder":"/d/Bagi/k","build":{}}})", kRow)));
            ASSERT_TRUE(fetched.has_value());
            EXPECT_EQ(fetched->folder, "/d/Bagi/k");
            EXPECT_EQ(fetched->build.id, 7);
        }

        TEST(BagiCiTest, ProgressIsThatOfTheLastLineWhateverTheName) {
            const auto first = ParseBagiCiProgress("[1/2] my project.zip 40%\n");
            ASSERT_TRUE(first);
            EXPECT_FLOAT_EQ(first->fraction, 0.2f);
            EXPECT_FALSE(first->packing);
            const auto last = ParseBagiCiProgress("[1/2] ?? ??.zip 100%\r\n[2/2] unpacking 50%\r\nnoise\n");
            ASSERT_TRUE(last);
            EXPECT_FLOAT_EQ(last->fraction, 0.75f);
            EXPECT_FALSE(last->packing);
            EXPECT_FALSE(ParseBagiCiProgress("[3/2] x 10%\n[1/2] x 101%\nbagi-ci: 5%\n"));
        }

        TEST(BagiCiTest, ProgressOfAPutSaysWhetherItStillPacks) {
            const auto packing = ParseBagiCiProgress("[1/1] packing 100%\nbagi-ci: packed\n");
            ASSERT_TRUE(packing);
            EXPECT_TRUE(packing->packing);
            const auto sending = ParseBagiCiProgress("[1/1] packing 100%\nbagi-ci: packed\n[1/1] packing-project.zip 30%\n");
            ASSERT_TRUE(sending);
            EXPECT_FALSE(sending->packing);
            EXPECT_FLOAT_EQ(sending->fraction, 0.3f);
        }

#if !defined(SDL_PLATFORM_WINDOWS) && !defined(SDL_PLATFORM_EMSCRIPTEN)
        Optional<BagiCiAnswer> WaitFor(IBagiCiRunner& runner) {
            // A limit of minutes: it only stops a run that never ends
            constexpr uint64_t kLimitMs = 60 * 1000;
            const uint64_t start = SDL_GetTicks();
            while (SDL_GetTicks() - start < kLimitMs) {
                if (Optional<BagiCiAnswer> answer = runner.Poll()) {
                    return answer;
                }
                SDL_Delay(2);
            }
            return std::nullopt;
        }

        TEST(BagiCiTest, RunnerAnswersTheReportAndTheErrorTailOnce) {
            const UniquePtr<IBagiCiRunner> runner = MakeBagiCiRunner();
            ASSERT_TRUE(runner->Start({String("/bin/sh"), String("-c"), String("echo noise; echo '{\"ok\":true}'; echo why >&2; exit 1")}).has_value());
            EXPECT_TRUE(runner->IsRunning());
            EXPECT_FALSE(runner->Start({String("/bin/sh")}).has_value());
            const Optional<BagiCiAnswer> answer = WaitFor(*runner);
            ASSERT_TRUE(answer.has_value());
            EXPECT_EQ(answer->exitCode, 1);
            EXPECT_EQ(answer->report, "{\"ok\":true}");
            EXPECT_EQ(answer->errorTail, "why\n");
            EXPECT_FALSE(runner->IsRunning());
            EXPECT_FALSE(runner->Poll());
        }

        TEST(BagiCiTest, RunnerCancelEndsTheCommand) {
            const UniquePtr<IBagiCiRunner> runner = MakeBagiCiRunner();
            ASSERT_TRUE(runner->Start({String("/bin/sleep"), String("600")}).has_value());
            runner->Cancel();
            const Optional<BagiCiAnswer> answer = WaitFor(*runner);
            ASSERT_TRUE(answer.has_value());
            EXPECT_NE(answer->exitCode, 0);
        }
#endif

    }  // namespace

}  // namespace BECore::Tests
