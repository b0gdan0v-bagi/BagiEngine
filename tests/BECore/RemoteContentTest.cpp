// The files a web page does not carry: who holds them, what of them is there, and when they leave

#include <BECore/FakeRemoteBackend.h>
#include <BECore/Resource/DataTexturePath.h>
#include <Common/EngineEnvironment.h>
#include <Common/TempPath.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kPicture = "assets/streamed/a.png";
        constexpr StringView kCooked = "assets/streamed/a.png.ktx2";
        constexpr StringView kConfig = "config/streamed/m.bin";
        constexpr StringView kRoad = "config/streamed/road.xml";

        class RemoteContentTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                const String index = MakeStreamedIndex(_dir, {kPicture, kCooked, kConfig, kRoad}, R"(<node ref="streamed/road"><file path="config/streamed/road.xml"/></node>)");
                const auto loaded = _content.LoadIndex(StringView(index.data(), index.size()));
                ASSERT_TRUE(loaded) << loaded.error().c_str();
                auto backend = MakeUnique<FakeRemoteBackend>();
                _backend = backend.get();
                _content.SetBackend(eastl::move(backend));
            }

            void TearDown() override {
                RemoveDirectory(_dir);
            }

            IntrusivePtr<RemoteFiles> Hold(StringView path) {
                IntrusivePtr<RemoteFiles> files = _content.MakeHold();
                files->Add(PoolString::Intern(path));
                return files;
            }

            bool Here(StringView path) const {
                return PathExists(_dir / path);
            }

            Path _dir = TestTempDirectory("remote_content");
            RemoteContent _content;
            FakeRemoteBackend* _backend = nullptr;
        };

    }  // namespace

    TEST_F(RemoteContentTest, WithoutAnIndexEverythingIsThere) {
        RemoteContent content;
        const IntrusivePtr<RemoteFiles> files = content.MakeHold();

        files->Add(PoolString::Intern(kPicture));
        files->AddNode("streamed/road"_intern);

        EXPECT_FALSE(content.HasIndex());
        EXPECT_FALSE(content.ListsNode("streamed/road"_intern));
        EXPECT_EQ(files->GetState(), RemoteState::Ready);
    }

    TEST_F(RemoteContentTest, AFileThatIsNotListedIsThere) {
        const IntrusivePtr<RemoteFiles> files = Hold("assets/preloaded.png");

        EXPECT_EQ(files->GetState(), RemoteState::Ready);
        EXPECT_TRUE(_backend->started.empty());
    }

    TEST_F(RemoteContentTest, AFileIsComingUntilItArrivesWithItsCookedPicture) {
        const IntrusivePtr<RemoteFiles> files = Hold(kPicture);
        ASSERT_EQ(_backend->started.size(), 2u);
        EXPECT_EQ(files->GetState(), RemoteState::Coming);

        _backend->Deliver(kPicture);
        EXPECT_EQ(files->GetState(), RemoteState::Coming) << "the cooked picture is still on the way";
        _backend->Deliver(kCooked);

        EXPECT_EQ(files->GetState(), RemoteState::Ready);
        EXPECT_TRUE(Here(kPicture));
        EXPECT_TRUE(Here(kCooked));
    }

    TEST_F(RemoteContentTest, TheDataTextureOfAPictureBringsThePicture) {
        const IntrusivePtr<RemoteFiles> files = Hold(DataTexturePath(kPicture));

        EXPECT_EQ(_backend->CountStarted(kPicture), 1u);
        EXPECT_EQ(files->GetState(), RemoteState::Coming);
    }

    TEST_F(RemoteContentTest, AConfigFileBringsItsCookedTwin) {
        const IntrusivePtr<RemoteFiles> files = Hold("config/streamed/m.xml");

        EXPECT_EQ(_backend->CountStarted(kConfig), 1u);
    }

    TEST_F(RemoteContentTest, ANodeFileBringsWhatItsEntryLists) {
        ASSERT_TRUE(_content.ListsNode("streamed/road"_intern));
        EXPECT_FALSE(_content.ListsNode("streamed/other"_intern));
        EXPECT_FALSE(_content.IsNodeThere("streamed/road"_intern));
        const IntrusivePtr<RemoteFiles> files = _content.MakeHold();

        files->AddNode("streamed/road"_intern);
        _backend->DeliverAll();

        EXPECT_EQ(files->GetState(), RemoteState::Ready);
        EXPECT_TRUE(_content.IsNodeThere("streamed/road"_intern));
        EXPECT_TRUE(Here(kRoad));
    }

    TEST_F(RemoteContentTest, AFailedFileIsAskedForAgainOnceEveryHolderLetGo) {
        IntrusivePtr<RemoteFiles> first = Hold(kRoad);
        IntrusivePtr<RemoteFiles> second = Hold(kRoad);
        _backend->Fail(kRoad);
        EXPECT_EQ(first->GetState(), RemoteState::Failed);
        EXPECT_EQ(second->GetState(), RemoteState::Failed);
        EXPECT_EQ(first->FindFailed(), PoolString::Intern(kRoad));

        first.Reset();
        const IntrusivePtr<RemoteFiles> third = Hold(kRoad);
        EXPECT_EQ(third->GetState(), RemoteState::Failed) << "somebody still holds the failed one";
        EXPECT_EQ(_backend->CountStarted(kRoad), 1u);
    }

    TEST_F(RemoteContentTest, AFailedFileNobodyHoldsIsFetchedAnew) {
        IntrusivePtr<RemoteFiles> files = Hold(kRoad);
        _backend->Fail(kRoad);
        ASSERT_EQ(files->GetState(), RemoteState::Failed);
        files.Reset();

        const IntrusivePtr<RemoteFiles> again = Hold(kRoad);

        EXPECT_EQ(again->GetState(), RemoteState::Coming);
        EXPECT_EQ(_backend->CountStarted(kRoad), 2u);
    }

    TEST_F(RemoteContentTest, ASharedFileLeavesWithItsLastHolderOnceNoLoadIsOnItsWay) {
        IntrusivePtr<RemoteFiles> first = Hold(kRoad);
        IntrusivePtr<RemoteFiles> second = Hold(kRoad);
        _backend->DeliverAll();
        ASSERT_EQ(second->GetState(), RemoteState::Ready);
        EXPECT_EQ(_backend->started.size(), 1u) << "one download, however many holders";

        first.Reset();
        _content.Update(true);
        EXPECT_TRUE(Here(kRoad));
        second.Reset();
        _content.Update(false);
        EXPECT_TRUE(Here(kRoad)) << "a load on its way could still read it";
        _content.Update(true);

        EXPECT_FALSE(Here(kRoad));
        EXPECT_EQ(_backend->CountRemoved(kRoad), 1u);
    }

    TEST_F(RemoteContentTest, AFileThatIsHeldAgainBeforeItLeftIsNotFetchedAgain) {
        IntrusivePtr<RemoteFiles> files = Hold(kRoad);
        _backend->DeliverAll();
        ASSERT_EQ(files->GetState(), RemoteState::Ready);
        files.Reset();

        files = Hold(kRoad);
        _content.Update(true);

        EXPECT_EQ(files->GetState(), RemoteState::Ready);
        EXPECT_EQ(_backend->CountStarted(kRoad), 1u);
        EXPECT_TRUE(Here(kRoad));
    }

    TEST_F(RemoteContentTest, ADownloadNobodyWaitsForIsAborted) {
        IntrusivePtr<RemoteFiles> files = Hold(kRoad);

        files.Reset();
        _content.Update(true);

        EXPECT_EQ(_backend->aborted.size(), 1u);
        EXPECT_TRUE(_backend->removed.empty());
    }

    TEST_F(RemoteContentTest, TheFoldersOfTheListedFilesAreThereForTheMounts) {
        EXPECT_TRUE(IsFolder(_dir / "assets/streamed"));
        EXPECT_TRUE(IsFolder(_dir / "config/streamed"));
    }

    TEST_F(RemoteContentTest, AnIndexThatIsNotWholeIsRefused) {
        const StringView broken[] = {"<streamed", "<other/>", R"(<streamed><file path="assets/a.png" root="/r" url="u"/></streamed>)",
                                     R"(<streamed><file path="../a.png" root="/r" url="u" size="1"/></streamed>)", R"(<streamed><node ref="n"><file path="config/absent.xml"/></node></streamed>)"};
        for (const StringView index : broken) {
            RemoteContent content;
            EXPECT_FALSE(content.LoadIndex(index)) << index.data();
        }
    }

}  // namespace BECore::Tests
