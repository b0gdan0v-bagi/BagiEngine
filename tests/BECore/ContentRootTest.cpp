#include "ContentRootTest.h"

#include <BECore/Assert/AssertEvent.h>
#include <BECore/Cook/ContentRoot.h>
#include <Common/AssertBridge.h>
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

}  // namespace BECore::Tests
