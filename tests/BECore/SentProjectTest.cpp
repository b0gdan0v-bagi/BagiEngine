#include <BECore/File/File.h>
#include <BECore/FileSystem/SentProject.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        class SentProjectTest : public ::testing::Test {
        protected:
            SentProjectTest() {
                WriteFile(_project / "project.xml", R"(<project name="K" startScene="main"/>)");
                WriteFile(_project / "config" / "SceneConfig.xml", "<SceneManager/>");
            }

            String Fingerprint() const {
                const auto files = HashProjectFiles(_project);
                EXPECT_TRUE(files.has_value()) << (files ? "" : files.error().c_str());
                return files ? files->fingerprint : String();
            }

            String Stamp() const {
                const auto stamp = StampProjectFiles(_project);
                EXPECT_TRUE(stamp.has_value()) << (stamp ? "" : stamp.error().c_str());
                return stamp ? *stamp : String();
            }

            TestTempFolder _root{"SentProject"};
            Path _project = _root.Root() / "project";
        };

        TEST_F(SentProjectTest, WhatTheSendLeavesOutDoesNotCount) {
            const String fingerprint = Fingerprint();
            const String stamp = Stamp();
            for (const StringView name : {StringView(".DS_Store"), StringView("Thumbs.db"), StringView("desktop.ini"), StringView("__pycache__/a.pyc"), StringView(".git/HEAD"), StringView(".env"),
                                          StringView(".Env.local"), StringView("settings.local.json"), StringView("._scene")}) {
                WriteFile(_project / name, "x");
                WriteFile(_project / "assets" / name, "x");
            }
            WriteFile(_project / "dist" / "out.bin", "x");
            WriteFile(_project / ".bagi-backup" / "content-1" / "a.xml", "x");

            EXPECT_EQ(Fingerprint(), fingerprint);
            EXPECT_EQ(Stamp(), stamp);
        }

        TEST_F(SentProjectTest, TheSourcesOfAssetsGoWithASend) {
            const String before = Fingerprint();
            WriteFile(_project / "sources" / "rock.blend", "x");
            EXPECT_NE(Fingerprint(), before);
        }

        TEST_F(SentProjectTest, WhatIsLeftOutAtTheTopOnlyCountsDeeper) {
            for (const StringView name : {StringView("assets/dist/a"), StringView("assets/.bagi-backup/a"), StringView("assets/env"), StringView("assets/settings.json")}) {
                const String before = Fingerprint();
                WriteFile(_project / name, "x");
                EXPECT_NE(Fingerprint(), before) << name.data();
            }
        }

        TEST_F(SentProjectTest, AnAddedChangedRenamedOrRemovedFileIsAnotherProject) {
            const Path file = _project / "assets" / "a.txt";
            Vector<String> seen{Fingerprint()};
            const auto differs = [&](const char* step) {
                const String now = Fingerprint();
                EXPECT_EQ(std::find(seen.begin(), seen.end(), now), seen.end()) << step;
                seen.push_back(now);
            };
            WriteFile(file, "one");
            differs("added");
            WriteFile(file, "two");
            differs("changed, the same size");
            ASSERT_TRUE(RenameFile(file.View(), (_project / "assets" / "b.txt").View()).has_value());
            differs("renamed");
            ASSERT_TRUE(RemoveFile((_project / "assets" / "b.txt").View()).has_value());
            EXPECT_EQ(Fingerprint(), seen.front());
        }

        TEST_F(SentProjectTest, ATouchedFileMovesTheStampOnly) {
            const auto before = HashProjectFiles(_project);
            ASSERT_TRUE(before.has_value());
            EXPECT_EQ(Stamp(), before->stamp);

            SetWriteTime(_project / "config" / "SceneConfig.xml", -std::chrono::hours{1});

            EXPECT_NE(Stamp(), before->stamp);
            EXPECT_EQ(Fingerprint(), before->fingerprint);
        }

#ifndef _WIN32
        TEST_F(SentProjectTest, ALinkCountsAsWhatItLeadsTo) {
            const Path outside = _root.Root() / "shared";
            WriteFile(outside / "art" / "a.txt", "one");
            WriteFile(outside / "b.txt", "one");
            CreateSymlink(_project / "art", outside / "art");
            CreateSymlink(_project / "b.txt", outside / "b.txt");
            const String linked = Fingerprint();

            WriteFile(outside / "art" / "a.txt", "two");
            const String changedInFolder = Fingerprint();
            EXPECT_NE(changedInFolder, linked);
            WriteFile(outside / "b.txt", "two");
            EXPECT_NE(Fingerprint(), changedInFolder);
        }

        TEST_F(SentProjectTest, ALinkThatLeadsNowhereOrLoopsCannotBeTold) {
            CreateSymlink(_project / "gone", _root.Root() / "no such file");
            EXPECT_FALSE(HashProjectFiles(_project).has_value());
            RemoveDirectory(_project / "gone");

            CreateSymlink(_project / "loop", _project);
            EXPECT_FALSE(HashProjectFiles(_project).has_value());
            EXPECT_FALSE(StampProjectFiles(_project).has_value());
        }
#endif

        TEST_F(SentProjectTest, ACancelledReadingTellsNothing) {
            const std::atomic<bool> cancel{true};
            EXPECT_FALSE(HashProjectFiles(_project, &cancel).has_value());
        }

        TEST_F(SentProjectTest, TheRecordKeepsUnknownKeysAndABrokenOneIsNoRecord) {
            EXPECT_FALSE(ReadProjectBuildRecord(_project));
            const Path file = _project / ".bagi-backup" / kProjectBuildRecordFile;
            WriteFile(file, R"({"later":[1]})");
            EXPECT_FALSE(ReadProjectBuildRecord(_project));

            ASSERT_TRUE(WriteProjectBuildRecord(_project, {"K", 7, "a", "mac", "t", "f", "s"}).has_value());
            const Optional<ProjectBuildRecord> read = ReadProjectBuildRecord(_project);
            const ProjectBuildRecord& record = Require(read);
            EXPECT_EQ(record.project, "K");
            EXPECT_EQ(record.build, 7);
            EXPECT_EQ(record.sha256, "a");
            EXPECT_EQ(record.machine, "mac");
            EXPECT_EQ(record.madeAt, "t");
            EXPECT_EQ(record.files, "f");
            EXPECT_EQ(record.stamp, "s");
            EXPECT_NE(ReadFile(file).find("\"later\""), String::npos);

            for (const StringView broken : {StringView("{"), StringView("[]"), StringView(R"({"project":"K","build":"7","sha256":"a","machine":"m","madeAt":"t","files":"","stamp":""})")}) {
                WriteFile(file, broken);
                EXPECT_FALSE(ReadProjectBuildRecord(_project)) << broken.data();
            }
        }

    }  // namespace

}  // namespace BECore::Tests
