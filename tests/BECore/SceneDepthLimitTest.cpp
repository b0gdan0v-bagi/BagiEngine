#include <BECore/Config/XmlDepth.h>
#include <BECore/Config/XmlDocument.h>
#include <BECore/Format/Format.h>
#include <BECore/Reflection/ReaderLimits.h>
#include <BECore/Scene/SceneDetachedRead.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/SceneNodeFiles.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        /// @p depth elements one inside another, a `<node>` named @p name and its `<children>` in turn, one element a line, with @p inside in the deepest one
        String DeepNode(size_t depth, StringView inside = {}, StringView name = "n") {
            String text;
            for (size_t i = 0; i < depth; ++i) {
                if (i % 2 == 0) {
                    text += Format("<node name=\"{}\">\n", i == 0 ? name : StringView("n")).c_str();
                } else {
                    text += "<children>\n";
                }
            }
            text.append(inside.data(), inside.size());
            for (size_t i = depth; i > 0; --i) {
                text += (i - 1) % 2 == 0 ? "</node>\n" : "</children>\n";
            }
            return text;
        }

        /// A scene file of one scene `Deep` with @p nodes, which stand at the depth 5
        String SceneOf(StringView nodes) {
            return Format("<SceneManager><scenes><scene type=\"Scene\" name=\"Deep\"><nodes>\n{}\n</nodes></scene></scenes></SceneManager>\n", nodes);
        }

        bool Says(StringView message, StringView part) {
            return message.find(part) != StringView::npos;
        }

        class SceneDepthLimitTest : public ::testing::Test {
        protected:
            void SetUp() override {
                MakeDirectory(_folder.Root() / "nodes");
            }

            void WriteNode(StringView ref, StringView text) const {
                WriteFile(_folder.Root() / Format("{}.xml", ref), text);
            }

            Path WriteScene(StringView nodes) const {
                const Path path = _folder.Root() / "SceneConfig.xml";
                WriteFile(path, SceneOf(nodes));
                return path;
            }

            NodeFileLoader Loader() const {
                return MakeDirectoryNodeLoader(_folder.Root());
            }

            /// The expansion of @p scene, which keeps what was cut out of the limit's reach and says so once
            void ExpectCut(const Path& scene, StringView named) const {
                pugi::xml_document out;
                const NodeExpansion expansion = LoadSceneDocument(scene, out);
                EXPECT_TRUE(expansion.cutByLimit);
                ASSERT_EQ(expansion.errors.size(), 1u);
                EXPECT_TRUE(Says(expansion.errors.front(), named)) << expansion.errors.front().c_str();
                EXPECT_TRUE(Says(expansion.errors.front(), "scene 'Deep'")) << expansion.errors.front().c_str();
                EXPECT_FALSE(FindTooDeepElement(out));
                EXPECT_TRUE(FindTooDeepElement(out, ReaderLimits::kMaxXmlNesting - 1)) << "cut above the limit";
            }

            TestTempFolder _folder{"SceneDepthLimitTest"};
        };

    }  // namespace

    TEST_F(SceneDepthLimitTest, ANodeFileReadsAtTheLimitAndOneElementDeeperIsRefusedWithItsNameAndLine) {
        WriteNode("nodes/Full", DeepNode(ReaderLimits::kMaxXmlNesting));
        WriteNode("nodes/Over", DeepNode(ReaderLimits::kMaxXmlNesting + 1));
        NodeFileLoader loader = Loader();
        pugi::xml_document out;
        String error;

        EXPECT_TRUE(loader("nodes/Full", out, error)) << error.c_str();

        EXPECT_FALSE(loader("nodes/Over", out, error));
        EXPECT_TRUE(StringView(error).starts_with(kNodeFileLimitError)) << error.c_str();
        EXPECT_TRUE(Says(error, "Over.xml")) << error.c_str();
        EXPECT_TRUE(Says(error, Format("line {} ", ReaderLimits::kMaxXmlNesting + 1))) << error.c_str();
        EXPECT_FALSE(out.first_child());
    }

    TEST_F(SceneDepthLimitTest, FortyThousandLevelsEndInAnError) {
        constexpr size_t kDepth = 40000;
        const Path scene = WriteScene(DeepNode(kDepth));
        pugi::xml_document out;
        const NodeExpansion read = LoadSceneDocument(scene, out);
        ASSERT_EQ(read.errors.size(), 1u);
        EXPECT_TRUE(Says(read.errors.front(), "SceneConfig.xml")) << read.errors.front().c_str();
        EXPECT_FALSE(out.first_child());

        XmlDocument document;
        EXPECT_FALSE(document.LoadFromFile(scene));
        EXPECT_FALSE(document.GetRefusal().empty());

        WriteNode("nodes/Huge", DeepNode(kDepth));
        NodeFileLoader loader = Loader();
        pugi::xml_document node;
        String error;
        EXPECT_FALSE(loader("nodes/Huge", node, error));
        EXPECT_TRUE(StringView(error).starts_with(kNodeFileLimitError)) << error.c_str();

        const NodeExpansion instanced = LoadSceneDocument(WriteScene("<node ref=\"nodes/Huge\"/>"), out);
        EXPECT_TRUE(instanced.cutByLimit);
        ASSERT_EQ(instanced.errors.size(), 1u);
        EXPECT_TRUE(Says(instanced.errors.front(), "nodes/Huge")) << instanced.errors.front().c_str();
        EXPECT_EQ(instanced.expanded, 0u);
    }

    TEST_F(SceneDepthLimitTest, AFileOverTheSizeLimitIsRefusedWithTheLimit) {
        const String limit = Format("{}", ReaderLimits::kMaxXmlDocumentBytes);
        const Path scene = WriteScene("<node name=\"a\"/>");
        ResizeFile(scene, ReaderLimits::kMaxXmlDocumentBytes + 1);
        pugi::xml_document out;
        const NodeExpansion read = LoadSceneDocument(scene, out);
        ASSERT_EQ(read.errors.size(), 1u);
        EXPECT_TRUE(Says(read.errors.front(), limit)) << read.errors.front().c_str();
        EXPECT_FALSE(out.first_child());

        WriteNode("nodes/Big", "<node name=\"a\"/>");
        ResizeFile(_folder.Root() / "nodes/Big.xml", ReaderLimits::kMaxXmlDocumentBytes + 1);
        NodeFileLoader loader = Loader();
        String error;
        EXPECT_FALSE(loader("nodes/Big", out, error));
        EXPECT_TRUE(StringView(error).starts_with(kNodeFileLimitError)) << error.c_str();
        EXPECT_TRUE(Says(error, limit)) << error.c_str();
    }

    TEST_F(SceneDepthLimitTest, FilesWithinTheLimitThatComposePastItAreCutThere) {
        WriteNode("nodes/Outer", DeepNode(200, "<node ref=\"nodes/Inner\"/>\n"));
        WriteNode("nodes/Inner", DeepNode(200));
        ExpectCut(WriteScene("<node ref=\"nodes/Outer\"/>"), "nodes/Inner");

        NodeFileLoader loader = Loader();
        pugi::xml_document reference;
        ASSERT_TRUE(reference.load_string("<node ref=\"nodes/Outer\"/>"));
        pugi::xml_document out;
        String error;
        NestedNodeFindings nested;
        EXPECT_TRUE(ExpandNodeReference(reference.document_element(), loader, true, out, error, nullptr, &nested)) << error.c_str();
        EXPECT_TRUE(nested.cutByLimit);
        EXPECT_FALSE(FindTooDeepElement(out));

        pugi::xml_document content;
        ASSERT_TRUE(content.load_string(DeepNode(200, "<node ref=\"nodes/Inner\"/>\n").c_str()));
        EXPECT_TRUE(ExpandChildReferences(content.document_element(), loader).cutByLimit);
        EXPECT_FALSE(FindTooDeepElement(content));
    }

    TEST_F(SceneDepthLimitTest, APatchThatReachesPastTheLimitIsCutThere) {
        WriteNode("nodes/Deep", DeepNode(200));
        String path;
        for (int i = 0; i < 99; ++i) {
            path += "children[n].";
        }
        path += "children[extra]";
        ExpectCut(WriteScene(Format("<node ref=\"nodes/Deep\"><patch-add at-path=\"{}\">{}</patch-add></node>", path, DeepNode(100, {}, "extra"))), "nodes/Deep");
    }

    TEST_F(SceneDepthLimitTest, ADetachedReadOfADeepCompositionReturns) {
        WriteNode("nodes/Outer", DeepNode(200, "<node ref=\"nodes/Inner\"/>\n"));
        WriteNode("nodes/Inner", DeepNode(200));
        pugi::xml_document scene;
        ASSERT_TRUE(scene.load_string(SceneOf("<node ref=\"nodes/Outer\"/>").c_str()));
        NodeFileLoader loader = Loader();

        const Vector<DetachedNode> nodes = ReadSceneNodesDetached(scene.document_element().child("scenes").child("scene"), loader, DiagnosticsMode::Warn, "SceneDepthLimitTest");

        ASSERT_EQ(nodes.size(), 1u);
        EXPECT_TRUE(nodes.front().node);
        EXPECT_FALSE(nodes.front().nestedErrors.empty());
    }

}  // namespace BECore::Tests
