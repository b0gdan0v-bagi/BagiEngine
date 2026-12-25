#include <BECore/Config/ContentVersion.h>
#include <BECore/Logger/LogEvent.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/SceneNodeInstance.h>
#include <BECore/Scene/Streaming/NodeFileRead.h>
#include <Common/ContentBinaryFiles.h>
#include <Common/EngineEnvironment.h>
#include <Common/HeldWorkers.h>
#include <Common/LogRecorder.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Common/Wait.h>
#include <TaskSystem/TaskManager.h>

namespace BECore::Tests {

    namespace {

        /// The node file text of a node that stands at @p x, with @p children in it
        String NodeXml(StringView name, int x, StringView children = {}) {
            return Format(R"(<node contentVersion="{}" name="{}"><components><component type="TransformComponent" x="{}"/></components><children>{}</children></node>)", kContentVersion, name, x,
                          children);
        }

        float XOf(const SceneNode& node) {
            return Require(node.FindTransform()).GetPosition().x;
        }

        /// What a read makes: the node of the file, and its children where they are made apart
        struct Made {
            IntrusivePtr<SceneNode> node;
            Vector<IntrusivePtr<SceneNode>> children;
        };

        Made Make(NodeFileRead& read, StringView what) {
            Made made;
            size_t count = 0;
            made.node = read.MakeRoot(what, count);
            if (made.node) {
                for (const auto& child : made.node->TakeLoadedChildren()) {
                    made.children.push_back(child);
                }
            }
            while (read.GetNextChildSize() != 0) {
                made.children.push_back(read.MakeChild(what));
            }
            return made;
        }

    }  // namespace

    class NodeFileReadTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
#if BE_SINGLE_THREAD
            GTEST_SKIP() << "needs worker threads (BE_SINGLE_THREAD)";
#endif
            _dir = TestTempDirectory("BagiNodeFileReadTest");
            MakeEmptyDirectory(_dir / "config");
            _fs.AddContentRoot(_dir);
            _fs.Initialize();
        }

        void TearDown() override {
            RemoveDirectory(_dir);
        }

        Path FileOf(StringView ref, StringView extension) const {
            return _dir / "config" / Format("{}{}", ref, extension);
        }

        void WriteXml(StringView ref, StringView text) const {
            WriteFile(FileOf(ref, ".xml"), text);
        }

        /// The cooked form of the node file whose XML is @p text
        void WriteCooked(StringView ref, StringView text) const {
            pugi::xml_document document;
            ASSERT_TRUE(document.load_buffer(text.data(), text.size()));
            WriteContentBin(FileOf(ref, ".bin"), "SceneNode", *DeserializeNode(document.document_element(), "test"));
        }

        /// A read of @p ref that the task has finished; the files are gone then, so what comes of it reads none
        IntrusivePtr<NodeFileRead> ReadAndRemoveFiles(StringView ref) {
            IntrusivePtr<NodeFileRead> read = NodeFileRead::Start(_fs, ref);
            EXPECT_TRUE(WaitUntil([&] { return read->IsDone(); }));
            RemoveDirectory(_dir);
            return read;
        }

        Path _dir;
        FileSystem _fs;
    };

    TEST_F(NodeFileReadTest, AnXmlFileAndWhatItNestsAreReadByTheTask) {
        WriteXml("nodes/Inner", NodeXml("Inner", 7));
        WriteXml("nodes/Top", NodeXml("Top", 2, R"(<node ref="nodes/Inner" name="Left"/>)"));

        const Made made = Make(*ReadAndRemoveFiles("nodes/Top"), "test");

        ASSERT_NE(made.node, nullptr);
        EXPECT_EQ(made.node->GetSourceRef(), "nodes/Top"_intern);
        EXPECT_EQ(XOf(*made.node), 2.0f);
        const SceneNode& child = Require(At(made.children, 0));
        EXPECT_EQ(child.GetName(), "Left"_intern);
        EXPECT_EQ(child.GetSourceRef(), "nodes/Inner"_intern);
        EXPECT_EQ(XOf(child), 7.0f);
    }

    TEST_F(NodeFileReadTest, ACookedFileIsMadeFromTheBytesTheTaskRead) {
        WriteCooked("nodes/Cooked", NodeXml("Cooked", 3));

        const IntrusivePtr<SceneNode> node = Make(*ReadAndRemoveFiles("nodes/Cooked"), "test").node;

        ASSERT_NE(node, nullptr);
        EXPECT_EQ(node->GetName(), "Cooked"_intern);
        EXPECT_EQ(node->GetSourceRef(), "nodes/Cooked"_intern);
        EXPECT_EQ(XOf(*node), 3.0f);
    }

    TEST_F(NodeFileReadTest, ACookedFileThatAnXmlOneNestsIsTakenInWithItsOverrides) {
        WriteCooked("nodes/Cooked", NodeXml("Cooked", 3));
        WriteXml("nodes/Top", NodeXml("Top", 2, R"(<node ref="nodes/Cooked" name="Right"><components><component type="TransformComponent" x="9"/></components></node>)"));
        LogRecorder log;

        const Made made = Make(*ReadAndRemoveFiles("nodes/Top"), "test");

        ASSERT_NE(made.node, nullptr);
        const SceneNode& child = Require(At(made.children, 0));
        EXPECT_EQ(child.GetName(), "Right"_intern);
        EXPECT_EQ(child.GetSourceRef(), "nodes/Cooked"_intern);
        EXPECT_EQ(XOf(child), 9.0f);
        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Error, {}), 0u);
    }

    TEST_F(NodeFileReadTest, AMissingAndABrokenFileAreOneErrorEach) {
        WriteXml("nodes/Broken", "<node name=");
        WriteContentBytes(FileOf("nodes/Damaged", ".bin"), Vector<uint8_t>{});
        WriteXml("nodes/Holed", NodeXml("Holed", 1, R"(<node ref="nodes/Gone"/>)"));
        const IntrusivePtr<NodeFileRead> absent = NodeFileRead::Start(_fs, "nodes/Absent");
        const IntrusivePtr<NodeFileRead> broken = NodeFileRead::Start(_fs, "nodes/Broken");
        const IntrusivePtr<NodeFileRead> damaged = NodeFileRead::Start(_fs, "nodes/Damaged");
        const IntrusivePtr<NodeFileRead> holed = NodeFileRead::Start(_fs, "nodes/Holed");
        ASSERT_TRUE(WaitUntil([&] { return absent->IsDone() && broken->IsDone() && damaged->IsDone() && holed->IsDone(); }));
        LogRecorder log;

        EXPECT_EQ(Make(*absent, "piece").node, nullptr);
        EXPECT_EQ(Make(*broken, "piece").node, nullptr);
        EXPECT_EQ(Make(*damaged, "piece").node, nullptr);
        const Made made = Make(*holed, "piece");
        LogEvent::Flush();

        ASSERT_NE(made.node, nullptr);
        EXPECT_TRUE(made.children.empty()) << "the reference that cannot be used goes alone";
        for (const char* ref : {"nodes/Absent", "nodes/Broken", "nodes/Damaged", "nodes/Gone"}) {
            EXPECT_EQ(log.Count(LogLevel::Error, {"piece", ref}), 1u) << ref;
        }
        EXPECT_EQ(log.Count(LogLevel::Error, {}), 4u);
    }

    TEST_F(NodeFileReadTest, WithEveryWorkerBusyTheReadIsLateAndNothingWaitsForIt) {
        WriteXml("nodes/Top", NodeXml("Top", 2));
        HeldWorkers held(*TaskManager::GetInstance().GetThreadPool(), true);
        ASSERT_TRUE(held.AllHeld());

        const IntrusivePtr<NodeFileRead> read = NodeFileRead::Start(_fs, "nodes/Top");
        EXPECT_FALSE(read->IsDone());

        held.Release();
        EXPECT_TRUE(WaitUntil([&] { return read->IsDone(); }));
    }

    TEST_F(NodeFileReadTest, ADroppedReadThatHasNotBegunReadsNothing) {
        WriteXml("nodes/Top", NodeXml("Top", 2));
        HeldWorkers held(*TaskManager::GetInstance().GetThreadPool(), true);
        ASSERT_TRUE(held.AllHeld());
        // A file system that is gone when the task runs: a read that still looked into it would not survive
        UniquePtr<FileSystem> gone = MakeUnique<FileSystem>();
        gone->AddContentRoot(_dir);
        gone->Initialize();

        IntrusivePtr<NodeFileRead> dropped = NodeFileRead::Start(*gone, "nodes/Top");
        dropped.Reset();
        gone.reset();
        held.Release();

        const IntrusivePtr<NodeFileRead> next = NodeFileRead::Start(_fs, "nodes/Top");
        EXPECT_TRUE(WaitUntil([&] { return next->IsDone(); }));
    }

}  // namespace BECore::Tests
