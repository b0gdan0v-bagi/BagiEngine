#include "ContentRootTest.h"

#include <BECore/Assert/AssertEvent.h>
#include <BECore/Cook/ContentRoot.h>
#include <BECore/Cook/ContentRootRead.h>
#include <Common/AssertBridge.h>
#include <Common/ContentBinaryFiles.h>
#include <Common/CookTestSupport.h>
#include <Common/Printers.h>
#include <Generated/ContentRootTest.gen.hpp>
#include <gtest/gtest.h>

namespace BECore::Tests {

    using namespace ContentRootTestData;

    namespace {

        ContentRoot MakeRoot(StringView name = "game") {
            ContentRoot root;
            root.name = name;
            root.mount = "assets";
            root.folder = "content";
            root.types.push_back(ContentRootFolderOf<RootGemDoc>("gems"));
            root.types.push_back(ContentRootFolderOf<RootLevelDoc>("levels"));
            return root;
        }

        /// Registers @p root and returns how many engine assertions it raised (0 where assertions are compiled out)
        int RegisterCountingAsserts(ContentRootRegistry& registry, const ContentRoot& root) {
            int asserts = 0;
            const AssertBridge::Capture capture([&asserts](const AssertEvent&) { ++asserts; });
            registry.Register(root);
            return asserts;
        }

        constexpr StringView kGemXml = R"(<asset>
  <sim>
    <RootGemDoc id="3" kind="ruby" shape="Square" bonus="5">
      <rules><rule label="a" weight="2"/><rule label="b" weight="4"/></rules>
    </RootGemDoc>
  </sim>
  <visual><RootSpriteLooks tint="red"/></visual>
  <editor><Anything x="1"/></editor>
</asset>
)";

        /// The document @p text of the gems folder as XML
        std::expected<ContentDocumentReader, String> OpenGem(const ContentRoot& root, StringView text) {
            return OpenContentXml(root, root.types[0], "ruby", text);
        }

        /// What one read of an opened document says: the text of the object, and the findings (the close of the scopes included) joined
        struct ReadResult {
            String text;
            String findings;
        };

        ReadResult ReadDocument(const ContentRootFolder& folder, ContentDocumentReader& document) {
            ReadResult result;
            result.text = folder.cooker.describe(folder.cooker, document.Reader());
            Vector<String> findings;
            document.Finish(findings);
            for (const String& finding : findings) {
                result.findings += finding + "\n";
            }
            return result;
        }

        /// The refusal of @p text as a gems document: the message of the open, else the findings of the read, empty for a clean document
        String RefusalOf(const ContentRoot& root, StringView text) {
            auto document = OpenGem(root, text);
            if (!document) {
                return document.error();
            }
            return ReadDocument(root.types[0], *document).findings;
        }

        RootGemRule MakeRule(StringView label, int32_t weight) {
            RootGemRule rule;
            rule.label = String(label);
            rule.weight = weight;
            return rule;
        }

        /// The object of kGemXml, written by hand
        RootGemDoc GemObject() {
            RootGemDoc gem;
            gem.id = 3;
            gem.kind = "ruby"_intern;
            gem.shape = RootGemShape::Square;
            gem.bonus = 5;
            gem.rules.push_back(MakeRule("a", 2));
            gem.rules.push_back(MakeRule("b", 4));
            return gem;
        }

    }  // namespace

    TEST(ContentRootTest, ARegisteredRootIsFoundByNameAndListedInOrder) {
        ContentRootRegistry registry;
        const CookableContentRoot first(MakeRoot("first"), registry);
        const CookableContentRoot second(MakeRoot("second"), registry);

        ASSERT_EQ(registry.All().size(), 2U);
        EXPECT_EQ(registry.All()[0].name, "first");
        EXPECT_EQ(registry.All()[1].name, "second");
        ASSERT_NE(registry.Find("second"), nullptr);
        EXPECT_EQ(registry.Find("second")->types.size(), 2U);
        EXPECT_EQ(registry.Find("third"), nullptr);
    }

    TEST(ContentRootTest, AConfigNameIsTakenApartIntoRootTypeFolderAndIdOrRefused) {
        ContentRootRegistry registry;
        registry.Register(MakeRoot("game"));
        registry.Register(MakeRoot("game/extra"));

        const Optional<ContentDocumentRef> nested = registry.FindDocument("game/levels/sub/first");
        ASSERT_TRUE(nested.has_value());
        EXPECT_EQ(nested->root->name, "game");
        EXPECT_EQ(nested->typeIndex, 1U);
        EXPECT_EQ(nested->id, "sub/first");
        const Optional<ContentDocumentRef> longer = registry.FindDocument("game/extra/gems/ruby");
        ASSERT_TRUE(longer.has_value());
        EXPECT_EQ(longer->root->name, "game/extra");
        EXPECT_EQ(longer->id, "ruby");
        EXPECT_FALSE(registry.FindDocument("game/gems/").has_value());
        EXPECT_FALSE(registry.FindDocument("game/gems").has_value());
        EXPECT_FALSE(registry.FindDocument("game/typo/ruby").has_value());
        EXPECT_FALSE(registry.FindDocument("other/gems/ruby").has_value());
        EXPECT_FALSE(registry.FindDocument("gamegems/ruby").has_value());
        EXPECT_FALSE(registry.FindDocument("ApplicationConfig").has_value());
    }

    TEST(ContentRootTest, AFolderOfAReflectedTypeCooksItAsAStrictConfigOfThatType) {
        const ContentRootFolder gems = ContentRootFolderOf<RootGemDoc>("gems");

        EXPECT_EQ(gems.folder, "gems");
        EXPECT_EQ(gems.cooker.stem, "gems");
        EXPECT_EQ(gems.cooker.rootType, "RootGemDoc");
        EXPECT_TRUE(gems.cooker.strictValues);
        EXPECT_NE(gems.cooker.cook, nullptr);
        EXPECT_NE(gems.cooker.describe, nullptr);
        EXPECT_NE(gems.cooker.makeRoot, nullptr);
    }

    TEST(ContentRootTest, ARootRefusedByARuleIsNotRegisteredAndTheFirstOfAKindStays) {
        ContentRootRegistry registry;
        registry.Register(MakeRoot());

        ContentRoot onConfig = MakeRoot("onConfig");
        onConfig.mount = "config";
        ContentRoot repeatedFolder = MakeRoot("repeatedFolder");
        repeatedFolder.types.push_back(ContentRootFolderOf<RootLevelDoc>("gems"));
        ContentRoot emptyFolder = MakeRoot("emptyFolder");
        emptyFolder.types.push_back(ContentRootFolderOf<RootLevelDoc>(""));
        ContentRoot nestedFolder = MakeRoot("nestedFolder");
        nestedFolder.types.push_back(ContentRootFolderOf<RootLevelDoc>("a/b"));
        ContentRoot noName = MakeRoot("");
        ContentRoot noFolder = MakeRoot("noFolder");
        noFolder.folder = "";
        ContentRoot badSuffix = MakeRoot("badSuffix");
        badSuffix.suffix = ".asset.json";
        ContentRoot bareSuffix = MakeRoot("bareSuffix");
        bareSuffix.suffix = ".xml";
        ContentRoot sameName = MakeRoot("game");
        sameName.folder = "other";

        for (const ContentRoot* refused : {&onConfig, &repeatedFolder, &emptyFolder, &nestedFolder, &noName, &noFolder, &badSuffix, &bareSuffix, &sameName}) {
            const int asserts = RegisterCountingAsserts(registry, *refused);
            EXPECT_EQ(asserts, ENGINE_ENABLE_ASSERTS ? 1 : 0) << "root '" << String(refused->name).c_str() << "'";
        }

        ASSERT_EQ(registry.All().size(), 1U);
        EXPECT_EQ(registry.All()[0].folder, "content");
    }

    TEST(ContentRootTest, ABinarySuffixIsTheXmlSuffixWithBin) {
        EXPECT_EQ(BinarySuffixOf(".asset.xml"), ".asset.bin");
        EXPECT_EQ(BinarySuffixOf(".doc.xml"), ".doc.bin");
        EXPECT_TRUE(BinarySuffixOf(".asset.json").empty());
        EXPECT_TRUE(BinarySuffixOf(".xml").empty());
        EXPECT_TRUE(BinarySuffixOf("").empty());
    }

    TEST(ContentRootTest, ADocumentOfATypeFolderIsClassifiedByItsFormAndNamedWithoutTheSuffix) {
        const ContentRoot root = MakeRoot();

        const ContentPathClass xml = ClassifyContentPath(root, "gems/ruby.asset.xml");
        EXPECT_EQ(xml.kind, ContentPathKind::Xml);
        EXPECT_EQ(xml.typeIndex, 0U);
        EXPECT_EQ(xml.name, "ruby");

        const ContentPathClass binary = ClassifyContentPath(root, "levels/easy/first.asset.bin");
        EXPECT_EQ(binary.kind, ContentPathKind::Binary);
        EXPECT_EQ(binary.typeIndex, 1U);
        EXPECT_EQ(binary.name, "easy/first");
    }

    TEST(ContentRootTest, ADocumentOutsideATypeFolderIsMisplacedWithAReason) {
        const ContentRoot root = MakeRoot();

        const ContentPathClass direct = ClassifyContentPath(root, "ruby.asset.xml");
        EXPECT_EQ(direct.kind, ContentPathKind::Misplaced);
        EXPECT_NE(direct.reason.find("content"), String::npos) << direct.reason.c_str();

        const ContentPathClass unknown = ClassifyContentPath(root, "gem/ruby.asset.xml");
        EXPECT_EQ(unknown.kind, ContentPathKind::Misplaced);
        EXPECT_NE(unknown.reason.find("'gem'"), String::npos) << unknown.reason.c_str();

        EXPECT_EQ(ClassifyContentPath(root, "gem/ruby.asset.bin").kind, ContentPathKind::Misplaced);
    }

    TEST(ContentRootTest, AFileWithoutTheDocumentSuffixOrAHiddenOneIsNoDocument) {
        const ContentRoot root = MakeRoot();

        EXPECT_EQ(ClassifyContentPath(root, "gems/readme.md").kind, ContentPathKind::Other);
        EXPECT_EQ(ClassifyContentPath(root, "gems/ruby.xml").kind, ContentPathKind::Other);
        EXPECT_EQ(ClassifyContentPath(root, "gems/ruby.asset.json").kind, ContentPathKind::Other);
        EXPECT_EQ(ClassifyContentPath(root, "gems/.DS_Store").kind, ContentPathKind::Other);

        const ContentPathClass hiddenDocument = ClassifyContentPath(root, "gems/.ruby.asset.xml");
        EXPECT_EQ(hiddenDocument.kind, ContentPathKind::Other);
        EXPECT_FALSE(hiddenDocument.reason.empty());
        EXPECT_EQ(ClassifyContentPath(root, ".git/gems/ruby.asset.xml").kind, ContentPathKind::Other);
        EXPECT_EQ(ClassifyContentPath(root, "gems/.hidden/ruby.asset.xml").kind, ContentPathKind::Other);
    }

    TEST(ContentRootTest, ARootWithAnotherSuffixClassifiesByThatSuffix) {
        ContentRoot root = MakeRoot();
        root.suffix = ".doc.xml";

        EXPECT_EQ(ClassifyContentPath(root, "gems/ruby.doc.xml").kind, ContentPathKind::Xml);
        EXPECT_EQ(ClassifyContentPath(root, "gems/ruby.doc.bin").kind, ContentPathKind::Binary);
        EXPECT_EQ(ClassifyContentPath(root, "gems/ruby.asset.xml").kind, ContentPathKind::Other);
    }

    TEST(ContentRootTest, ADocumentIsReadFromXmlAndTheOtherPartsAreKnownAndNotEntered) {
        const ContentRoot root = MakeRoot();

        auto document = OpenGem(root, kGemXml);
        ASSERT_TRUE(document.has_value()) << document.error().c_str();
        const ReadResult read = ReadDocument(root.types[0], *document);

        EXPECT_TRUE(read.findings.empty()) << read.findings.c_str();
        EXPECT_NE(read.text.find("ruby"), String::npos) << read.text.c_str();
        EXPECT_NE(read.text.find("Square"), String::npos) << read.text.c_str();
    }

    TEST(ContentRootTest, ADocumentReadFromTheBinaryItWasWrittenAsGivesTheSameText) {
        const ContentRoot root = MakeRoot();
        CookTestTree tree;
        const Path file = tree.Root() / "ruby.asset.bin";
        WriteContentBin(file, "RootGemDoc", GemObject());

        auto fromXml = OpenGem(root, kGemXml);
        ASSERT_TRUE(fromXml.has_value()) << fromXml.error().c_str();
        auto fromBinary = OpenContentBinary(file, root.types[0]);
        ASSERT_TRUE(fromBinary.has_value()) << fromBinary.error().c_str();

        const ReadResult xml = ReadDocument(root.types[0], *fromXml);
        const ReadResult binary = ReadDocument(root.types[0], *fromBinary);
        EXPECT_TRUE(binary.findings.empty()) << binary.findings.c_str();
        EXPECT_EQ(xml.text, binary.text);
    }

    TEST(ContentRootTest, AnXmlDocumentWithAFaultIsRefusedWithTheTypeTheDocumentTheLineAndThePath) {
        const ContentRoot root = MakeRoot();

        const String unknown = RefusalOf(root, "<asset>\n<sim>\n<RootGemDoc id=\"1\" bogus=\"2\"/>\n</sim>\n</asset>");
        EXPECT_NE(unknown.find("bogus"), String::npos) << unknown.c_str();
        EXPECT_NE(unknown.find("line 3"), String::npos) << unknown.c_str();

        const String malformed = RefusalOf(root, "<asset><sim><RootGemDoc id=\"seven\"/></sim></asset>");
        EXPECT_NE(malformed.find("id"), String::npos) << malformed.c_str();

        const String repeatedVisual = RefusalOf(root, "<asset><sim><RootGemDoc id=\"1\"/></sim><visual/><visual/></asset>");
        EXPECT_NE(repeatedVisual.find("visual"), String::npos) << repeatedVisual.c_str();

        const String twoObjects = RefusalOf(root, "<asset><sim><RootGemDoc id=\"1\"/><RootGemDoc id=\"2\"/></sim></asset>");
        EXPECT_NE(twoObjects.find("RootGemDoc"), String::npos) << twoObjects.c_str();
    }

    TEST(ContentRootTest, ADocumentWithoutItsObjectOrPartOrRootIsRefusedAtTheOpen) {
        const ContentRoot root = MakeRoot();

        const String noObject = RefusalOf(root, "<asset><sim/></asset>");
        EXPECT_NE(noObject.find("RootGemDoc 'ruby'"), String::npos) << noObject.c_str();
        EXPECT_NE(noObject.find("expected one <RootGemDoc>"), String::npos) << noObject.c_str();

        // An object of another folder's type is no object of this one
        EXPECT_NE(RefusalOf(root, "<asset><sim><RootLevelDoc title=\"x\"/></sim></asset>").find("expected one <RootGemDoc>"), String::npos);
        EXPECT_NE(RefusalOf(root, "<asset><visual/></asset>").find("there is no <sim> part"), String::npos);
        EXPECT_NE(RefusalOf(root, "<doc><sim><RootGemDoc/></sim></doc>").find("the root element is <doc>"), String::npos);
        EXPECT_NE(RefusalOf(root, "<asset><sim>").find("not XML"), String::npos);
        EXPECT_FALSE(RefusalOf(root, "").empty());
    }

    TEST(ContentRootTest, ADocumentOverTheLimitOfTheXmlReaderIsRefused) {
        const ContentRoot root = MakeRoot();
        const String huge(ReaderLimits::kMaxXmlDocumentBytes + 1, ' ');

        EXPECT_NE(RefusalOf(root, huge).find("larger than the limit"), String::npos);
    }

    TEST(ContentRootTest, ACookedFileOfAnotherLayoutOrTypeOrDamagedIsRefusedWithTheMessageOfTheLoader) {
        const ContentRoot root = MakeRoot();
        CookTestTree tree;
        const Path stale = tree.Root() / "stale.asset.bin";
        const Path otherType = tree.Root() / "other.asset.bin";
        const Path cut = tree.Root() / "cut.asset.bin";
        WriteContentBytes(stale, StampedContentBytesWithLayout("RootGemDoc", 12345, GemObject()));
        RootLevelDoc level;
        level.title = "first";
        WriteContentBin(otherType, "RootLevelDoc", level);
        Vector<uint8_t> bytes = StampedContentBytes("RootGemDoc", GemObject());
        bytes.resize(bytes.size() / 2);
        WriteContentBytes(cut, bytes);

        const auto staleResult = OpenContentBinary(stale, root.types[0]);
        ASSERT_FALSE(staleResult.has_value());
        EXPECT_NE(staleResult.error().find("cook"), String::npos) << staleResult.error().c_str();

        const auto otherResult = OpenContentBinary(otherType, root.types[0]);
        ASSERT_FALSE(otherResult.has_value());
        EXPECT_NE(otherResult.error().find("RootLevelDoc"), String::npos) << otherResult.error().c_str();

        EXPECT_FALSE(OpenContentBinary(cut, root.types[0]).has_value());
        EXPECT_FALSE(OpenContentBinary(tree.Root() / "missing.asset.bin", root.types[0]).has_value());
    }

    namespace {

        /// A two-layer tree with the mount `assets` and the root of MakeRoot() on it
        class ContentRootTree : public ::testing::Test {
        protected:
            void SetUp() override {
                _tree.MountSources("assets");
            }

            ContentRootListing List() const {
                return ListContentRootDocuments(_tree.Sources(), _root);
            }

            static const ContentRootDocument* Find(const ContentRootListing& listing, StringView typeFolder, StringView name) {
                for (const ContentRootDocument& document : listing.documents) {
                    if (document.name == name && StringView(document.virtualPath).find(typeFolder) != StringView::npos) {
                        return &document;
                    }
                }
                return nullptr;
            }

            CookTestTree _tree;
            ContentRoot _root = MakeRoot();
        };

    }  // namespace

    TEST_F(ContentRootTree, TheUpperLayerWinsAcrossTheFormsAndTheListIsSortedByTypeFolderAndName) {
        _tree.WriteIn(0, "assets", "content/gems/ruby.asset.xml", kGemXml);
        _tree.WriteIn(0, "assets", "content/gems/amber.asset.xml", kGemXml);
        WriteContentBin(_tree.SourceRoot(1, "assets") / "content/gems/ruby.asset.bin", "RootGemDoc", GemObject());
        _tree.WriteIn(1, "assets", "content/levels/first.asset.xml", "<asset/>");
        _tree.WriteIn(1, "assets", "content/gems/sub/opal.asset.xml", kGemXml);

        const ContentRootListing listing = List();

        EXPECT_TRUE(listing.errors.empty()) << (listing.errors.empty() ? "" : listing.errors[0].c_str());
        ASSERT_EQ(listing.documents.size(), 4U);
        EXPECT_EQ(listing.documents[0].name, "amber");
        EXPECT_EQ(listing.documents[0].layer, 0U);
        EXPECT_FALSE(listing.documents[0].binary);
        EXPECT_EQ(listing.documents[0].virtualPath, "assets/content/gems/amber.asset.xml");
        EXPECT_EQ(listing.documents[1].name, "ruby");
        EXPECT_EQ(listing.documents[1].layer, 1U);
        EXPECT_TRUE(listing.documents[1].binary);
        EXPECT_EQ(listing.documents[1].virtualPath, "assets/content/gems/ruby.asset.bin");
        EXPECT_EQ(listing.documents[2].name, "sub/opal");
        EXPECT_EQ(listing.documents[3].name, "first");
        EXPECT_EQ(listing.documents[3].typeIndex, 1U);
    }

    TEST_F(ContentRootTree, AnUpperXmlHidesALowerBinary) {
        WriteContentBin(_tree.SourceRoot(0, "assets") / "content/gems/ruby.asset.bin", "RootGemDoc", GemObject());
        _tree.WriteIn(1, "assets", "content/gems/ruby.asset.xml", kGemXml);

        const ContentRootListing listing = List();

        ASSERT_EQ(listing.documents.size(), 1U);
        EXPECT_EQ(listing.documents[0].layer, 1U);
        EXPECT_FALSE(listing.documents[0].binary);
    }

    TEST_F(ContentRootTree, BothFormsInOneLayerAreAnErrorAndTheNameIsAbsentFromEveryLayer) {
        _tree.WriteIn(0, "assets", "content/gems/opal.asset.xml", kGemXml);
        _tree.WriteIn(1, "assets", "content/gems/opal.asset.xml", kGemXml);
        WriteContentBin(_tree.SourceRoot(1, "assets") / "content/gems/opal.asset.bin", "RootGemDoc", GemObject());
        _tree.WriteIn(0, "assets", "content/gems/ruby.asset.xml", kGemXml);

        const ContentRootListing listing = List();

        ASSERT_EQ(listing.documents.size(), 1U);
        EXPECT_EQ(listing.documents[0].name, "ruby");
        ASSERT_EQ(listing.errors.size(), 1U);
        EXPECT_NE(listing.errors[0].find("opal"), String::npos) << listing.errors[0].c_str();
    }

    TEST_F(ContentRootTree, ADocumentOutsideATypeFolderIsAnErrorAndOtherFilesAreNoDocuments) {
        _tree.WriteIn(0, "assets", "content/stray.asset.xml", kGemXml);
        _tree.WriteIn(0, "assets", "content/gem/typo.asset.xml", kGemXml);
        _tree.WriteIn(0, "assets", "content/gems/notes.md", "notes");
        _tree.WriteIn(0, "assets", "content/gems/.hidden.asset.xml", kGemXml);
        _tree.WriteIn(0, "assets", "content/gems/picture.png", "png");
        _tree.WriteIn(0, "assets", "content/other/picture.png", "png");

        const ContentRootListing listing = List();

        EXPECT_TRUE(listing.documents.empty());
        ASSERT_EQ(listing.errors.size(), 2U);
        EXPECT_NE(listing.errors[1].find("stray.asset.xml"), String::npos) << listing.errors[1].c_str();
        EXPECT_NE(listing.errors[0].find("'gem'"), String::npos) << listing.errors[0].c_str();
    }

    TEST_F(ContentRootTree, AFolderThatIsNotThereListsNothing) {
        const ContentRootListing listing = List();

        EXPECT_TRUE(listing.documents.empty());
        EXPECT_TRUE(listing.errors.empty());
    }

    TEST_F(ContentRootTree, AListedDocumentIsOpenedByItsFormAndNamedInItsMessages) {
        _tree.WriteIn(0, "assets", "content/gems/ruby.asset.xml", kGemXml);
        _tree.WriteIn(0, "assets", "content/gems/broken.asset.xml", "<asset><sim/></asset>");
        WriteContentBin(_tree.SourceRoot(1, "assets") / "content/gems/amber.asset.bin", "RootGemDoc", GemObject());

        const ContentRootListing listing = List();
        ASSERT_EQ(listing.documents.size(), 3U);

        const ContentRootDocument* amber = Find(listing, "gems", "amber");
        const ContentRootDocument* broken = Find(listing, "gems", "broken");
        const ContentRootDocument* ruby = Find(listing, "gems", "ruby");
        ASSERT_TRUE(amber && broken && ruby);

        auto fromBinary = OpenContentRootDocument(_root, *amber);
        auto fromXml = OpenContentRootDocument(_root, *ruby);
        ASSERT_TRUE(fromBinary.has_value()) << fromBinary.error().c_str();
        ASSERT_TRUE(fromXml.has_value()) << fromXml.error().c_str();
        EXPECT_EQ(ReadDocument(_root.types[0], *fromBinary).text, ReadDocument(_root.types[0], *fromXml).text);

        const auto refused = OpenContentRootDocument(_root, *broken);
        ASSERT_FALSE(refused.has_value());
        EXPECT_NE(refused.error().find("'broken'"), String::npos) << refused.error().c_str();
    }

}  // namespace BECore::Tests
