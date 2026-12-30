// The cook over a tree in which one file at a time is damaged: its row is `Failed`, no `.bin` of it stays and every other file cooks as
// it did. The tree holds a file for every cooker of the program, so a new cooker fails the test until it has one.

#include <BECore/ContentRootCookTest.h>
#include <BECore/Cook/ContentCooker.h>
#include <BECore/Cook/ContentRoot.h>
#include <BECore/Reflection/ReaderLimits.h>
#include <Common/CookTestSupport.h>
#include <Common/Printers.h>
#include <pugixml.hpp>

namespace BECore::Tests {

    namespace {

        using RootCookTestData::CookGemDoc;

        /// Its widget types are only in the application executables, where `--cook-verify` checks it
        constexpr StringView kApplicationOnlyStem = "PlayWidgetsConfig";
        constexpr StringView kRootMount = "assets";
        constexpr StringView kGemFile = "content/gems/ruby.asset.xml";
        constexpr StringView kGemCooked = "content/gems/ruby.asset.bin";

        struct HandWritten {
            StringView stem;
            StringView text;
        };

        /// The cookers the engine ships no file for
        constexpr Array<HandWritten, 2> kHandWritten = {{
            {"AppsConfig", R"(<root><defaultApp name="Chess"/></root>)"},
            {"TextureLibrary", R"(<root><sprites><sprite name="Plain" texturePath="assets/a.png"><srcRect x="1" y="2" w="3" h="4"/></sprite></sprites></root>)"},
        }};

        CORE_ENUM(Damage, uint8_t, CutInHalf, UnknownAttribute, UnknownElement)

        struct TreeFile {
            String mount;   ///< `config` or the mount of the content root
            String path;    ///< Relative to the layer of the mount
            String cooked;  ///< What the cook writes for it, relative to the same place
            String text;
        };

        String DamagedText(const String& text, Damage damage) {
            if (damage == Damage::CutInHalf) {
                return text.substr(0, text.size() / 2);
            }
            pugi::xml_document document;
            EXPECT_TRUE(document.load_buffer(text.data(), text.size()));
            pugi::xml_node root = document.document_element();
            if (damage == Damage::UnknownAttribute) {
                root.append_attribute("notAFieldOfAnything").set_value("1");
            } else {
                root.append_child("notAnElementOfAnything");
            }
            struct Writer : pugi::xml_writer {
                String text;
                void write(const void* data, size_t size) override {
                    text.append(static_cast<const char*>(data), size);
                }
            } writer;
            document.save(writer);
            return eastl::move(writer.text);
        }

        ContentRoot MakeRoot() {
            ContentRoot root;
            root.name = "game";
            root.mount = kRootMount;
            root.folder = "content";
            root.types.push_back(ContentRootFolderOf<CookGemDoc>("gems"));
            return root;
        }

    }  // namespace

    class ContentCookDamagedFilesTest : public ::testing::Test {
    protected:
        void SetUp() override {
            _tree.MountSources(kRootMount);
            _roots.Register(MakeRoot());

            const Path engineConfig = Path(__FILE__).Parent().Parent().Parent() / "config";
            for (const ContentCooker& cooker : ContentCookRegistry::GetInstance().All()) {
                if (cooker.stem == kApplicationOnlyStem) {
                    continue;
                }
                const String name = Format("{}.xml", cooker.stem);
                if (IsFile(engineConfig / name)) {
                    Add("config", name, ReadFile(engineConfig / name));
                    continue;
                }
                const auto written = std::find_if(kHandWritten.begin(), kHandWritten.end(), [&](const HandWritten& file) { return file.stem == cooker.stem; });
                ASSERT_NE(written, kHandWritten.end()) << "the cooker of '" << String(cooker.stem).c_str() << "' has no file here: add one";
                Add("config", name, String(written->text));
            }
            ASSERT_FALSE(_files.empty());

            Add("config", "SceneConfig.xml", SceneText(R"(<node name="Lone" layer="1"/>)"));
            Add("config", "nodes/Hud.xml", HudNodeText("Hud"));
            Add(String(kRootMount), String(kGemFile), R"(<asset><sim><CookGemDoc id="1" kind="ruby"><rules><rule label="a" weight="2"/></rules></CookGemDoc></sim></asset>)");
        }

        void Add(const String& mount, const String& path, const String& text) {
            String cooked = mount == kRootMount ? String(kGemCooked) : String(Path(StringView(path)).ReplaceExtension(".bin").View());
            WriteSource(mount, path, text);
            _files.push_back({mount, path, eastl::move(cooked), text});
        }

        void WriteSource(StringView mount, StringView path, StringView text) const {
            _tree.WriteIn(0, mount, path, text);
        }

        CookReport Cook() const {
            return CookContent(_tree.Sources(), _tree.Out(), ContentCookRegistry::GetInstance(), &FindShaderToolPaths, nullptr, _roots);
        }

        static const CookRow* RowOf(const CookReport& report, const TreeFile& file) {
            for (const CookRow& row : report.rows) {
                if (row.layer == 0 && row.mount == file.mount && row.path == file.path) {
                    return &row;
                }
            }
            return nullptr;
        }

        bool HasCooked(const TreeFile& file) const {
            return IsFile(_tree.Out() / "layer0" / file.mount / file.cooked);
        }

        /// Every file but @p damaged is cooked and its `.bin` is there
        void ExpectTheOthersCooked(const CookReport& report, const TreeFile* damaged) const {
            for (const TreeFile& file : _files) {
                if (&file == damaged) {
                    continue;
                }
                const CookRow* row = RowOf(report, file);
                ASSERT_NE(row, nullptr) << file.path.c_str();
                EXPECT_EQ(row->outcome, CookOutcome::Cooked) << file.path.c_str();
                EXPECT_TRUE(HasCooked(file)) << file.path.c_str();
            }
        }

        CookTestTree _tree;
        ContentRootRegistry _roots;
        Vector<TreeFile> _files;
    };

    TEST_F(ContentCookDamagedFilesTest, TheUndamagedTreeCooksWhole) {
        const CookReport report = Cook();
        ASSERT_TRUE(report.Ok()) << report.ToText().c_str();
        ExpectTheOthersCooked(report, nullptr);
    }

    TEST_F(ContentCookDamagedFilesTest, ADamagedFileFailsItsRowAloneAndLeavesNoBin) {
        ASSERT_TRUE(Cook().Ok());
        for (const TreeFile& file : _files) {
            for (const Damage damage : EnumUtils<Damage>::Values()) {
                SCOPED_TRACE(Format("{}/{}, {}", file.mount, file.path, EnumUtils<Damage>::ToString(damage)).c_str());
                WriteSource(file.mount, file.path, DamagedText(file.text, damage));
                const CookReport report = Cook();
                WriteSource(file.mount, file.path, file.text);

                const CookRow* row = RowOf(report, file);
                ASSERT_NE(row, nullptr) << report.ToText().c_str();
                EXPECT_EQ(row->outcome, CookOutcome::Failed) << report.ToText().c_str();
                EXPECT_FALSE(HasCooked(file));
                ExpectTheOthersCooked(report, &file);
            }
        }
    }

    TEST_F(ContentCookDamagedFilesTest, ARefusedFileNamesWhyInItsCookFinding) {
        const TreeFile& file = _files.front();
        String deep;
        for (size_t level = 0; level <= ReaderLimits::kMaxXmlNesting; ++level) {
            deep += "<a>";
        }
        for (size_t level = 0; level <= ReaderLimits::kMaxXmlNesting; ++level) {
            deep += "</a>";
        }
        WriteSource(file.mount, file.path, deep);

        const CookReport report = Cook();

        const CookRow* row = RowOf(report, file);
        ASSERT_NE(row, nullptr) << report.ToText().c_str();
        EXPECT_EQ(row->outcome, CookOutcome::Failed);
        EXPECT_NE(report.ToText().find("nested deeper"), String::npos) << report.ToText().c_str();
    }

}  // namespace BECore::Tests
