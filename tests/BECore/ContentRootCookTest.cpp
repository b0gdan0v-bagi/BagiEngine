#include "ContentRootCookTest.h"

#include <BECore/Cook/ContentCook.h>
#include <BECore/Cook/ContentRoot.h>
#include <BECore/Cook/ContentRootRead.h>
#include <BECore/Cook/ContentVerify.h>
#include <BECore/Reflection/SchemaHash.h>
#include <Common/ContentBinaryFiles.h>
#include <Common/CookTestSupport.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Generated/ContentRootCookTest.gen.hpp>

namespace BECore::Tests {

    using namespace RootCookTestData;

    namespace {

        constexpr StringView kMount = "assets";
        constexpr size_t kGemsFolder = 0;

        ContentRoot MakeRoot(StringView mount = kMount) {
            ContentRoot root;
            root.name = "game";
            root.mount = mount;
            root.folder = "content";
            root.types.push_back(ContentRootFolderOf<CookGemDoc>("gems"));
            root.types.push_back(ContentRootFolderOf<CookLevelDoc>("levels"));
            return root;
        }

        String GemXml(int32_t id, StringView otherParts = {}) {
            return Format(R"(<asset><sim><CookGemDoc id="{}" kind="ruby"><rules><rule label="a" weight="2"/><rule label="b" weight="4"/></rules></CookGemDoc></sim>{}</asset>)", id, otherParts);
        }

        constexpr StringView kLevelXml = R"(<asset><sim><CookLevelDoc title="first" limit="30"/></sim></asset>)";

        /// A cook function that loses what the type holds in `rules`, as a hand-written cooker with a mistake would
        void CookWithoutRules(const ContentCooker& cooker, IDeserializer& reader, ISerializer& writer, Vector<String>& findings) {
            CookGemDoc gem;
            gem.Deserialize(reader);
            reader.FinishLoad();
            AppendFindings(reader, findings);
            if (!findings.empty()) {
                return;
            }
            gem.rules.clear();
            static_cast<void>(WriteContentStamp(writer, cooker.rootType));
            gem.Serialize(writer);
        }

        /// The text of the object @p reader is positioned in, and the findings of its close, one per line
        String DescribeAndFinish(const ContentRootFolder& folder, ContentDocumentReader& reader) {
            String text = folder.cooker.describe(folder.cooker, reader.Reader());
            Vector<String> findings;
            reader.Finish(findings);
            EXPECT_TRUE(findings.empty()) << (findings.empty() ? "" : findings[0].c_str());
            return text;
        }

        String Joined(const CookRow& row) {
            String text;
            for (const String& message : row.messages) {
                text += message + "\n";
            }
            return text;
        }

        /// A file system whose `assets` layers are the cooked layers of a cook, as a release mounts them
        class CookedAssets {
        public:
            CookedAssets(const Path& out, size_t layers) {
                for (size_t layer = 0; layer < layers; ++layer) {
                    EXPECT_TRUE(_fileSystem.Mount(PoolString::Intern(kMount), out / Format("layer{}", layer) / kMount)) << "layer " << layer;
                }
            }

            const FileSystem& Files() const {
                return _fileSystem;
            }

        private:
            FileSystem _fileSystem;
        };

    }  // namespace

    class ContentRootCook : public ::testing::Test {
    protected:
        void SetUp() override {
            _tree.MountSources(kMount);
            _roots.Register(MakeRoot());
        }

        /// Writes the document @p path (below the root's folder, with its suffix) of the source layer @p layer
        void Source(size_t layer, StringView path, StringView text) const {
            _tree.WriteIn(layer, kMount, Format("content/{}", path), text);
        }

        Path SourceFile(size_t layer, StringView path) const {
            return _tree.SourceRoot(layer, kMount) / "content" / path;
        }

        /// The place of a cooked file: `<out>/layer<k>/assets/content/<path>`
        Path Cooked(size_t layer, StringView path) const {
            return _tree.Out() / Format("layer{}", layer) / kMount / "content" / path;
        }

        CookReport Cook(const ContentRootRegistry* roots = nullptr) const {
            return CookContent(_tree.Sources(), _tree.Out(), _cookers, &FindShaderToolPaths, nullptr, roots != nullptr ? *roots : _roots);
        }

        CookReport Verify(const ContentRootRegistry* roots = nullptr) const {
            return VerifyCooked(_tree.Sources(), _tree.Out(), _cookers, roots != nullptr ? *roots : _roots);
        }

        /// The row of the file @p path below `content/` of the layer @p layer
        static const CookRow& RowOf(const CookReport& report, size_t layer, StringView path) {
            return Require(FindRow(report, layer, Format("content/{}", path)));
        }

        CookTestTree _tree;
        ContentCookRegistry _cookers;
        ContentRootRegistry _roots;
    };

    TEST_F(ContentRootCook, DocumentsOfTwoTypesInTwoLayersAreCookedPerLayerAndTheLoaderReadsThemBack) {
        Source(0, "gems/ruby.asset.xml", GemXml(1));
        Source(0, "gems/sub/opal.asset.xml", GemXml(2));
        Source(0, "levels/first.asset.xml", kLevelXml);
        Source(1, "gems/ruby.asset.xml", GemXml(3));

        const CookReport report = Cook();

        EXPECT_TRUE(report.Ok()) << report.ToText().c_str();
        EXPECT_EQ(RowOf(report, 0, "gems/sub/opal.asset.xml").outcome, CookOutcome::Cooked);
        EXPECT_EQ(Require(FindRow(report, 1, "content/gems/ruby.asset.xml")).mount, "assets");
        EXPECT_TRUE(IsFile(Cooked(0, "gems/ruby.asset.bin")));
        EXPECT_TRUE(IsFile(Cooked(1, "gems/ruby.asset.bin")));
        EXPECT_FALSE(IsFile(Cooked(0, "gems/ruby.asset.xml")));

        const CookedAssets cooked(_tree.Out(), CookTestTree::kLayers);
        const ContentRoot& root = Require(_roots.Find("game"));
        const ContentRootListing listing = ListContentRootDocuments(cooked.Files(), root);
        ASSERT_TRUE(listing.errors.empty());
        ASSERT_EQ(listing.documents.size(), 3U);
        // The upper layer's `ruby` wins; the order is the loader's (type folder, then name)
        const Vector<StringView> names{"ruby", "sub/opal", "first"};
        const Vector<String> sources{GemXml(3), GemXml(2), String(kLevelXml)};
        for (size_t i = 0; i < listing.documents.size(); ++i) {
            const ContentRootDocument& document = listing.documents[i];
            EXPECT_EQ(document.name, names[i]);
            EXPECT_TRUE(document.binary) << document.name.c_str();
            const ContentRootFolder& folder = root.types[document.typeIndex];
            auto fromBinary = OpenContentRootDocument(root, document);
            ASSERT_TRUE(fromBinary.has_value()) << fromBinary.error().c_str();
            auto fromXml = OpenContentXml(root, folder, document.name, sources[i]);
            ASSERT_TRUE(fromXml.has_value()) << fromXml.error().c_str();
            EXPECT_EQ(DescribeAndFinish(folder, *fromBinary), DescribeAndFinish(folder, *fromXml)) << document.name.c_str();
        }
    }

    TEST_F(ContentRootCook, OnlyThePartTheRootNamesIsWrittenToTheCookedFile) {
        Source(0, "gems/ruby.asset.xml", GemXml(1, R"(<visual><LooksLikeSomething tint="vivid-tint"/></visual><editor><Note text="note-text"/></editor>)"));

        const CookReport report = Cook();

        ASSERT_TRUE(report.Ok()) << report.ToText().c_str();
        const String bytes = ReadFile(Cooked(0, "gems/ruby.asset.bin"));
        EXPECT_EQ(bytes.find("vivid-tint"), String::npos);
        EXPECT_EQ(bytes.find("note-text"), String::npos);
        EXPECT_NE(bytes.find("CookGemDoc"), String::npos);
    }

    TEST_F(ContentRootCook, EveryFindingFailsItsFileAndLeavesNoCookedFile) {
        Source(0, "gems/good.asset.xml", GemXml(1));
        Source(0, "gems/unknown.asset.xml", R"(<asset><sim><CookGemDoc id="1" bogus="2"/></sim></asset>)");
        Source(0, "gems/malformed.asset.xml", R"(<asset><sim><CookGemDoc id="seven"/></sim></asset>)");
        Source(0, "gems/twice.asset.xml", R"(<asset><sim><CookGemDoc id="1"/><CookGemDoc id="2"/></sim></asset>)");
        Source(0, "gems/visuals.asset.xml", GemXml(1, "<visual/><visual/>"));
        Source(0, "gems/wrongType.asset.xml", R"(<asset><sim><CookLevelDoc title="x"/></sim></asset>)");
        Source(0, "stray.asset.xml", GemXml(1));
        Source(0, "typo/gem.asset.xml", GemXml(1));
        Source(0, "gems/both.asset.xml", GemXml(1));
        WriteContentBin(SourceFile(0, "gems/both.asset.bin"), "CookGemDoc", CookGemDoc{});

        const CookReport report = Cook();

        EXPECT_FALSE(report.Ok());
        EXPECT_EQ(RowOf(report, 0, "gems/good.asset.xml").outcome, CookOutcome::Cooked);
        EXPECT_TRUE(IsFile(Cooked(0, "gems/good.asset.bin")));
        EXPECT_NE(Joined(RowOf(report, 0, "gems/unknown.asset.xml")).find("bogus"), String::npos);
        EXPECT_NE(Joined(RowOf(report, 0, "gems/malformed.asset.xml")).find("id"), String::npos);
        EXPECT_NE(Joined(RowOf(report, 0, "gems/twice.asset.xml")).find("CookGemDoc"), String::npos);
        EXPECT_NE(Joined(RowOf(report, 0, "gems/visuals.asset.xml")).find("visual"), String::npos);
        EXPECT_NE(Joined(RowOf(report, 0, "gems/wrongType.asset.xml")).find("expected one <CookGemDoc>"), String::npos);
        EXPECT_NE(Joined(RowOf(report, 0, "stray.asset.xml")).find("not directly in"), String::npos);
        EXPECT_NE(Joined(RowOf(report, 0, "typo/gem.asset.xml")).find("'typo'"), String::npos);
        EXPECT_NE(Joined(RowOf(report, 0, "gems/both.asset.xml")).find("one layer"), String::npos);
        EXPECT_EQ(RowOf(report, 0, "gems/both.asset.bin").outcome, CookOutcome::Failed);
        for (const StringView failed : {"unknown", "malformed", "twice", "visuals", "wrongType", "both"}) {
            const String name(failed);
            EXPECT_EQ(RowOf(report, 0, Format("gems/{}.asset.xml", name)).outcome, CookOutcome::Failed) << name.c_str();
            EXPECT_FALSE(PathExists(Cooked(0, Format("gems/{}.asset.bin", name)))) << name.c_str();
        }
        EXPECT_FALSE(PathExists(Cooked(0, "stray.asset.xml")));
        EXPECT_FALSE(PathExists(Cooked(0, "stray.asset.bin")));
        EXPECT_FALSE(PathExists(Cooked(0, "typo")));
    }

    TEST_F(ContentRootCook, NotesAreSkippedHiddenFilesAreNoContentAndAnyOtherFileIsCopied) {
        Source(0, "gems/notes.md", "notes");
        Source(0, "gems/picture.png", "png-bytes");
        Source(0, "readme.txt", "readme");
        Source(0, "gems/.hidden.asset.xml", "not xml at all");
        Source(0, ".cache/x.asset.xml", "not xml at all");
        WriteContentBin(SourceFile(0, "levels/ready.asset.bin"), "CookLevelDoc", CookLevelDoc{});

        const CookReport report = Cook();

        EXPECT_TRUE(report.Ok()) << report.ToText().c_str();
        EXPECT_EQ(RowOf(report, 0, "gems/notes.md").outcome, CookOutcome::Skipped);
        EXPECT_FALSE(PathExists(Cooked(0, "gems/notes.md")));
        EXPECT_EQ(RowOf(report, 0, "gems/picture.png").outcome, CookOutcome::Copied);
        EXPECT_EQ(ReadFile(Cooked(0, "gems/picture.png")), "png-bytes");
        EXPECT_EQ(ReadFile(Cooked(0, "readme.txt")), "readme");
        EXPECT_EQ(RowOf(report, 0, "levels/ready.asset.bin").outcome, CookOutcome::Copied);
        EXPECT_EQ(ReadFileBytes(Cooked(0, "levels/ready.asset.bin")), ReadFileBytes(SourceFile(0, "levels/ready.asset.bin")));
        EXPECT_EQ(report.rows.size(), 4U);
        EXPECT_FALSE(PathExists(Cooked(0, ".cache")));
    }

    TEST_F(ContentRootCook, TheReportNamesTheLayerTheMountAndThePathOfEveryRow) {
        Source(0, "gems/ruby.asset.xml", GemXml(1));
        Source(0, "gems/bad.asset.xml", R"(<asset><sim><CookGemDoc bogus="2"/></sim></asset>)");
        Source(1, "gems/notes.md", "notes");

        const String text = Cook().ToText();

        EXPECT_NE(text.find("Cooked: layer0/assets/content/gems/ruby.asset.xml\n"), String::npos) << text.c_str();
        EXPECT_NE(text.find("Failed: layer0/assets/content/gems/bad.asset.xml: "), String::npos) << text.c_str();
        EXPECT_NE(text.find("Skipped: layer1/assets/content/gems/notes.md\n"), String::npos) << text.c_str();
        EXPECT_NE(text.find("1 cooked, 0 copied, 1 skipped, 1 failed\n"), String::npos) << text.c_str();
    }

    TEST_F(ContentRootCook, ASecondCookGivesTheSameBytesAndWhatLeftTheSourceLeavesTheOutput) {
        Source(0, "gems/ruby.asset.xml", GemXml(1));
        Source(0, "gems/amber.asset.xml", GemXml(2));
        ASSERT_TRUE(Cook().Ok());
        const Vector<uint8_t> first = ReadFileBytes(Cooked(0, "gems/ruby.asset.bin"));

        ASSERT_TRUE(Cook().Ok());
        EXPECT_EQ(ReadFileBytes(Cooked(0, "gems/ruby.asset.bin")), first);

        RemoveFileIfPresent(SourceFile(0, "gems/amber.asset.xml"));
        ASSERT_TRUE(Cook().Ok());
        EXPECT_FALSE(PathExists(Cooked(0, "gems/amber.asset.bin")));
        EXPECT_TRUE(IsFile(Cooked(0, "gems/ruby.asset.bin")));
    }

    TEST_F(ContentRootCook, ARootOnAMountNoLayerHoldsFailsAndOneInsideItsOutputIsRefused) {
        ContentRootRegistry unmounted;
        unmounted.Register(MakeRoot("nowhere"));
        const CookReport missing = Cook(&unmounted);

        EXPECT_FALSE(missing.Ok());
        const CookRow& row = missing.rows.back();
        EXPECT_EQ(row.mount, "nowhere");
        EXPECT_NE(Joined(row).find("no 'nowhere' layer"), String::npos) << Joined(row).c_str();
        EXPECT_NE(missing.ToText().find("Failed: layer0/nowhere: "), String::npos);

        _tree.MountSources("extra");
        ContentRootRegistry onExtra;
        onExtra.Register(MakeRoot("extra"));
        const CookReport inside = CookContent(_tree.Sources(), _tree.SourceRoot(0, "extra") / "out", _cookers, &FindShaderToolPaths, nullptr, onExtra);

        ASSERT_EQ(inside.rows.size(), 1U);
        EXPECT_NE(Joined(inside.rows[0]).find("inside the content folder"), String::npos) << Joined(inside.rows[0]).c_str();
    }

    TEST_F(ContentRootCook, ACleanCookVerifiesEveryFormOfFile) {
        Source(0, "gems/ruby.asset.xml", GemXml(1));
        Source(1, "levels/first.asset.xml", kLevelXml);
        Source(0, "gems/notes.md", "notes");
        Source(0, "gems/picture.png", "png-bytes");
        WriteContentBin(SourceFile(0, "levels/ready.asset.bin"), "CookLevelDoc", CookLevelDoc{});
        ASSERT_TRUE(Cook().Ok());

        const CookReport report = Verify();

        EXPECT_TRUE(report.Ok()) << report.ToText().c_str();
        EXPECT_EQ(RowOf(report, 0, "gems/ruby.asset.xml").outcome, CookOutcome::Cooked);
        EXPECT_EQ(RowOf(report, 1, "levels/first.asset.xml").outcome, CookOutcome::Cooked);
        EXPECT_EQ(RowOf(report, 0, "gems/notes.md").outcome, CookOutcome::Skipped);
        EXPECT_EQ(RowOf(report, 0, "gems/picture.png").outcome, CookOutcome::Copied);
        EXPECT_EQ(RowOf(report, 0, "levels/ready.asset.bin").outcome, CookOutcome::Copied);
    }

    TEST_F(ContentRootCook, ACookerThatDropsAFieldIsFoundByTheVerify) {
        Source(0, "gems/ruby.asset.xml", GemXml(1));
        ContentRoot dropping = MakeRoot();
        dropping.types[kGemsFolder].cooker.cook = &CookWithoutRules;
        ContentRootRegistry roots;
        roots.Register(dropping);
        ASSERT_TRUE(Cook(&roots).Ok());

        const CookReport report = Verify(&roots);

        EXPECT_FALSE(report.Ok());
        const String message = Joined(RowOf(report, 0, "gems/ruby.asset.xml"));
        EXPECT_NE(message.find("reads differently from the cooked file"), String::npos) << message.c_str();
        EXPECT_NE(message.find("line"), String::npos) << message.c_str();
    }

    TEST_F(ContentRootCook, ADamagedOrStaleCookedFileIsFailedWithTheReasonOfTheLoader) {
        Source(0, "gems/flipped.asset.xml", GemXml(1));
        Source(0, "gems/stale.asset.xml", GemXml(2));
        Source(0, "gems/other.asset.xml", GemXml(3));
        ASSERT_TRUE(Cook().Ok());
        Vector<uint8_t> bytes = ReadFileBytes(Cooked(0, "gems/flipped.asset.bin"));
        bytes.back() ^= 0xFF;
        WriteContentBytes(Cooked(0, "gems/flipped.asset.bin"), bytes);
        WriteContentBytes(Cooked(0, "gems/stale.asset.bin"), StampedContentBytesWithLayout("CookGemDoc", 12345, CookGemDoc{}));
        WriteContentBin(Cooked(0, "gems/other.asset.bin"), "CookLevelDoc", CookLevelDoc{});

        const CookReport report = Verify();

        EXPECT_EQ(RowOf(report, 0, "gems/flipped.asset.xml").outcome, CookOutcome::Failed);
        const String stale = Joined(RowOf(report, 0, "gems/stale.asset.xml"));
        EXPECT_NE(stale.find("the cooked file is refused"), String::npos) << stale.c_str();
        EXPECT_NE(stale.find("cook"), String::npos) << stale.c_str();
        EXPECT_NE(Joined(RowOf(report, 0, "gems/other.asset.xml")).find("CookLevelDoc"), String::npos);
    }

    TEST_F(ContentRootCook, ASourceChangedAfterTheCookIsFailedWhetherItReadsDifferentlyOrNotAtAll) {
        Source(0, "gems/edited.asset.xml", GemXml(1));
        Source(0, "gems/broken.asset.xml", GemXml(2));
        ASSERT_TRUE(Cook().Ok());
        Source(0, "gems/edited.asset.xml", GemXml(5));
        Source(0, "gems/broken.asset.xml", R"(<asset><sim><CookGemDoc id="2" bogus="1"/></sim></asset>)");

        const CookReport report = Verify();

        EXPECT_NE(Joined(RowOf(report, 0, "gems/edited.asset.xml")).find("reads differently"), String::npos);
        const String broken = Joined(RowOf(report, 0, "gems/broken.asset.xml"));
        EXPECT_NE(broken.find("the source document"), String::npos) << broken.c_str();
        EXPECT_NE(broken.find("bogus"), String::npos) << broken.c_str();
    }

    TEST_F(ContentRootCook, FilesOnlyOneSideHasAndCopiesThatDifferAreFailed) {
        Source(0, "gems/ruby.asset.xml", GemXml(1));
        Source(0, "gems/gone.asset.xml", GemXml(2));
        Source(0, "gems/notes.md", "notes");
        Source(0, "gems/picture.png", "png-bytes");
        ASSERT_TRUE(Cook().Ok());
        Source(0, "gems/new.asset.xml", GemXml(3));
        RemoveFileIfPresent(SourceFile(0, "gems/gone.asset.xml"));
        WriteFile(Cooked(0, "gems/notes.md"), "notes");
        WriteFile(Cooked(0, "gems/picture.png"), "other");

        const CookReport report = Verify();

        EXPECT_NE(Joined(RowOf(report, 0, "gems/new.asset.xml")).find("not in the cooked layer"), String::npos);
        EXPECT_NE(Joined(RowOf(report, 0, "gems/notes.md")).find("must not ship"), String::npos);
        EXPECT_NE(Joined(RowOf(report, 0, "gems/picture.png")).find("copy differs"), String::npos);
        EXPECT_NE(Joined(RowOf(report, 0, "gems/gone.asset.bin")).find("did not write it"), String::npos);
        EXPECT_EQ(RowOf(report, 0, "gems/ruby.asset.xml").outcome, CookOutcome::Cooked);
    }

    TEST_F(ContentRootCook, AMissingOrExtraCookedLayerIsFailedAndAnEmptyRootVerifies) {
        Source(0, "gems/ruby.asset.xml", GemXml(1));
        Source(1, "gems/amber.asset.xml", GemXml(2));
        ASSERT_TRUE(Cook().Ok());
        RemoveDirectory(_tree.Out() / "layer1" / kMount);
        MakeDirectory(_tree.Out() / "layer2" / kMount / "content");

        const CookReport report = Verify();

        EXPECT_FALSE(report.Ok());
        const String text = report.ToText();
        EXPECT_NE(text.find("Failed: layer1/assets/content: the cooked folder"), String::npos) << text.c_str();
        EXPECT_NE(text.find("Failed: layer2/assets: "), String::npos) << text.c_str();
        EXPECT_NE(text.find("has no source layer"), String::npos) << text.c_str();

        RemoveDirectory(_tree.Out());
        RemoveFileIfPresent(SourceFile(0, "gems/ruby.asset.xml"));
        RemoveFileIfPresent(SourceFile(1, "gems/amber.asset.xml"));
        ASSERT_TRUE(Cook().Ok());
        EXPECT_TRUE(Verify().Ok());
    }

}  // namespace BECore::Tests
