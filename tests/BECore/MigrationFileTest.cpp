#include <BECore/Format/Format.h>
#include <BECore/Migrate/MigrationFile.h>
#include <BECore/Migrate/MigrationRegistry.h>
#include <BECore/Migrate/XmlTextDocument.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    using Migrate::MigrationContext;
    using Migrate::MigrationFileResult;
    using Migrate::MigrationRegistry;
    using Migrate::MigrationStep;
    using Migrate::XmlTextDocument;
    using Migrate::XmlTextElement;

    namespace {

        Vector<XmlTextElement*> Items(XmlTextDocument& document) {
            return document.Root().FindAll([](const XmlTextElement& element) { return element.Name() == "item"; });
        }

        void Trace(XmlTextDocument& document, MigrationContext& context, StringView letter) {
            for (XmlTextElement* item : Items(document)) {
                String trace = item->Get("trace").value_or(String{});
                trace.append(letter.data(), letter.size());
                item->Set("trace", trace);
                context.Report(item, Format("item {} marked", item->Get("id").value_or(String{})));
            }
        }

        void MarkA(XmlTextDocument& document, MigrationContext& context) {
            Trace(document, context, "a");
        }

        void MarkB(XmlTextDocument& document, MigrationContext& context) {
            Trace(document, context, "b");
        }

        void Refuse(XmlTextDocument& document, MigrationContext& context) {
            for (XmlTextElement* item : Items(document)) {
                if (item->Has("bad")) {
                    context.Fail(item, Format("item {} cannot be moved", item->Get("id").value_or(String{})));
                }
                item->Set("touched", "1");
            }
        }

        void MarkGame(XmlTextDocument& document, MigrationContext& context) {
            for (XmlTextElement* item : Items(document)) {
                item->Set("game", "1");
            }
            context.Report(nullptr, "game step");
        }

        void MarkZed(XmlTextDocument& document, MigrationContext&) {
            for (XmlTextElement* item : Items(document)) {
                item->Set("zed", "1");
            }
        }

        constexpr MigrationStep kMarkA{1, "mark-a", &MarkA};
        constexpr MigrationStep kMarkB{2, "mark-b", &MarkB};
        constexpr MigrationStep kRefuse{1, "refuse", &Refuse};
        constexpr MigrationStep kGame{1, "game-rename", &MarkGame, "mine"};
        constexpr MigrationStep kZed{1, "zed-step", &MarkZed, "zed"};

        /// A registry the case needs to stand; a refusal fails it and leaves the engine's empty track
        MigrationRegistry RegistryOf(const Vector<MigrationStep>& engineSteps, const Vector<MigrationStep>& gameSteps = {}) {
            auto registry = MigrationRegistry::Create(engineSteps, gameSteps);
            if (!registry) {
                ADD_FAILURE() << registry.error().c_str();
                registry = MigrationRegistry::Create({});
            }
            return std::move(*registry);
        }

        MigrationFileResult Process(StringView text, const MigrationRegistry& registry) {
            return Migrate::ProcessContentFile("config/SceneConfig.xml", text, registry);
        }

        /// The new text, or nothing when the file is not to be written
        String After(const MigrationFileResult& result) {
            return result.after.value_or(String{});
        }

        String Error(const MigrationFileResult& result) {
            return result.error.value_or(String{});
        }

        String Scene(StringView version = "") {
            return Format("<?xml version=\"1.0\"?>\n<SceneManager{}>\n    <item id=\"x\"/>\n    <item id=\"y\"/>\n</SceneManager>\n", version);
        }

    }  // namespace

    TEST(MigrationFileTest, TheStepsRunInOrderAndTheStampIsTheLastVersion) {
        const MigrationRegistry registry = RegistryOf({kMarkB, kMarkA});
        const MigrationFileResult result = Process(Scene(), registry);
        ASSERT_TRUE(result.Ok()) << Error(result).c_str();
        EXPECT_EQ(After(result), "<?xml version=\"1.0\"?>\n<SceneManager contentVersion=\"3\">\n    <item id=\"x\" trace=\"ab\"/>\n    <item id=\"y\" trace=\"ab\"/>\n</SceneManager>\n");
        ASSERT_EQ(result.applied.size(), 2u);
        EXPECT_EQ(result.applied[0].step.name, "mark-a");
        EXPECT_EQ(result.applied[1].step.name, "mark-b");
        ASSERT_EQ(result.applied[0].notes.size(), 2u);
        EXPECT_EQ(result.applied[0].notes[0].line, 3u);
        EXPECT_EQ(result.applied[0].notes[0].text, "item x marked");

        const MigrationFileResult again = Process(After(result), registry);
        EXPECT_TRUE(again.Ok());
        EXPECT_FALSE(again.after.has_value());
        EXPECT_TRUE(again.applied.empty());
    }

    TEST(MigrationFileTest, AFileAtAMiddleVersionGetsOnlyTheLaterSteps) {
        const MigrationFileResult result = Process(Scene(" contentVersion=\"2\""), RegistryOf({kMarkA, kMarkB}));
        ASSERT_EQ(result.applied.size(), 1u);
        EXPECT_EQ(result.applied[0].step.name, "mark-b");
        EXPECT_NE(After(result).find("contentVersion=\"3\""), String::npos);
        EXPECT_NE(After(result).find("trace=\"b\""), String::npos);
    }

    TEST(MigrationFileTest, AFileNoStepChangesStillGetsTheStamp) {
        const MigrationFileResult result = Process("<SceneManager>\n  <scenes/>\n</SceneManager>\n", RegistryOf({kMarkA}));
        EXPECT_EQ(After(result), "<SceneManager contentVersion=\"2\">\n  <scenes/>\n</SceneManager>\n");
        ASSERT_EQ(result.applied.size(), 1u);
        EXPECT_TRUE(result.applied[0].notes.empty());
    }

    TEST(MigrationFileTest, AFailedStepLeavesTheFileWithoutANewText) {
        const MigrationFileResult result = Process("<SceneManager>\n  <item id=\"p\"/>\n  <item id=\"q\" bad=\"1\"/>\n</SceneManager>\n", RegistryOf({kRefuse, kMarkB}));
        EXPECT_FALSE(result.Ok());
        EXPECT_FALSE(result.after.has_value());
        EXPECT_FALSE(result.error.has_value());
        EXPECT_TRUE(result.applied.empty());
        ASSERT_EQ(result.failures.size(), 1u);
        EXPECT_EQ(result.failures[0].step.name, "refuse");
        EXPECT_EQ(result.failures[0].note.line, 3u);
        EXPECT_EQ(result.failures[0].note.text, "item q cannot be moved");
    }

    TEST(MigrationFileTest, TheLineEndingsTheMarkAndAMissingFinalNewlineStay) {
        const MigrationFileResult result = Process("\xEF\xBB\xBF<?xml version=\"1.0\"?>\r\n<SceneManager>\r\n  <item id=\"x\" />\r\n</SceneManager>", RegistryOf({kMarkA}));
        EXPECT_EQ(After(result), "\xEF\xBB\xBF<?xml version=\"1.0\"?>\r\n<SceneManager contentVersion=\"2\">\r\n  <item id=\"x\" trace=\"a\" />\r\n</SceneManager>");
    }

    TEST(MigrationFileTest, TheStampGoesLastAndOnALineOfItsOwnWhenTheRootSpansLines) {
        const MigrationRegistry registry = RegistryOf({kMarkA});
        EXPECT_EQ(After(Process("<SceneManager\n  a=\"1\"\n  b=\"2\">\n</SceneManager>\n", registry)), "<SceneManager\n  a=\"1\"\n  b=\"2\"\n  contentVersion=\"2\">\n</SceneManager>\n");
        EXPECT_EQ(After(Process("<node name=\"X\">\n  <item id=\"1\"/>\n</node>\n", registry)), "<node name=\"X\" contentVersion=\"2\">\n  <item id=\"1\" trace=\"a\"/>\n</node>\n");
    }

    TEST(MigrationFileTest, ABadVersionIsAnErrorOfTheFile) {
        const MigrationRegistry registry = RegistryOf({kMarkA});
        const Pair<StringView, StringView> cases[] = {
            {"two", "contentVersion=\"two\" is not a number"},
            {"-1", "contentVersion=\"-1\" is not a number"},
            {"", "contentVersion=\"\" is not a number"},
            {"0", "contentVersion=\"0\" is older than the first version (1); no step moves it"},
            {"9", "contentVersion=\"9\" is newer than this tool knows (2): update the engine"},
            {"99999999999999999999", "contentVersion=\"99999999999999999999\" is newer than this tool knows (2): update the engine"},
        };
        for (const auto& [value, message] : cases) {
            const MigrationFileResult result = Process(Scene(Format(" contentVersion=\"{}\"", value)), registry);
            EXPECT_EQ(Error(result), Format("config/SceneConfig.xml:2: {}", message)) << String(value).c_str();
            EXPECT_FALSE(result.after.has_value());
        }
    }

    TEST(MigrationFileTest, AFileThatDoesNotParseIsNamedWithLineAndColumn) {
        const MigrationRegistry registry = RegistryOf({kMarkA});
        EXPECT_EQ(Error(Process("<SceneManager>\n\xff</SceneManager>\n", registry)), "config/SceneConfig.xml:2:1: the file is not UTF-8");
        EXPECT_TRUE(StringView(Error(Process("<SceneManager><unclosed></SceneManager>", registry))).starts_with("config/SceneConfig.xml:1:"));
    }

    TEST(MigrationFileTest, AGameTrackHasItsOwnAttributeAndRunsAfterTheEngineTrack) {
        const MigrationRegistry registry = RegistryOf({kMarkA}, {kZed, kGame});
        const MigrationFileResult result = Process("<SceneManager>\n    <item id=\"x\"/>\n</SceneManager>\n", registry);
        EXPECT_EQ(After(result), "<SceneManager contentVersion=\"2\" contentVersion.mine=\"2\" contentVersion.zed=\"2\">\n    <item id=\"x\" trace=\"a\" game=\"1\" zed=\"1\"/>\n</SceneManager>\n");
        ASSERT_EQ(result.applied.size(), 3u);
        EXPECT_EQ(result.applied[1].step.name, "game-rename");
        EXPECT_EQ(result.applied[2].step.name, "zed-step");
        ASSERT_EQ(result.applied[1].notes.size(), 1u);
        EXPECT_EQ(result.applied[1].notes[0].line, 0u);
        EXPECT_FALSE(Process(After(result), registry).after.has_value());
    }

    TEST(MigrationFileTest, AGameAttributeIsReadOnlyByItsTrack) {
        const String scene = Scene(" contentVersion=\"2\" contentVersion.mine=\"5\"");
        const MigrationFileResult without = Process(scene, RegistryOf({kMarkA}));
        EXPECT_TRUE(without.Ok());
        EXPECT_FALSE(without.after.has_value());
        EXPECT_EQ(Error(Process(scene, RegistryOf({kMarkA}, {kGame}))), "config/SceneConfig.xml:2: contentVersion.mine=\"5\" is newer than this tool knows (2): update the engine");
    }

    TEST(MigrationFileTest, AnAbsentOrOlderManifestVersionIsStampedAndTheRestStays) {
        const MigrationRegistry registry = RegistryOf({kRefuse}, {kGame});
        for (const StringView recorded : {StringView(""), StringView(" contentVersion=\"1\"")}) {
            const String manifest = Format("<?xml version=\"1.0\"?>\n<!-- mine -->\n<project name=\"Game\" startScene=\"Main\"{}/>\n", recorded);
            const Optional<MigrationFileResult> result = Migrate::ProcessManifest("game/project.xml", manifest, registry);
            ASSERT_TRUE(result.has_value());
            EXPECT_EQ(After(*result), "<?xml version=\"1.0\"?>\n<!-- mine -->\n<project name=\"Game\" startScene=\"Main\" contentVersion=\"2\"/>\n");
            EXPECT_EQ(result->manifestStamp.value_or(String{}), recorded.empty() ? "contentVersion absent to 2" : "contentVersion 1 to 2");
            EXPECT_TRUE(result->applied.empty());
        }
    }

    TEST(MigrationFileTest, ACurrentManifestStaysAndABadVersionIsItsError) {
        const MigrationRegistry registry = RegistryOf({kMarkA});
        const auto of = [&](StringView version) { return Migrate::ProcessManifest("project.xml", Format("<project startScene=\"Main\" contentVersion=\"{}\"/>", version), registry); };
        const Optional<MigrationFileResult> current = of("2");
        ASSERT_TRUE(current.has_value());
        EXPECT_TRUE(current->Ok());
        EXPECT_FALSE(current->after.has_value());
        const Optional<MigrationFileResult> newer = of("3");
        ASSERT_TRUE(newer.has_value());
        EXPECT_EQ(Error(*newer), "project.xml:1: contentVersion=\"3\" is newer than this tool knows (2): update the engine");
        EXPECT_FALSE(newer->after.has_value());
    }

    TEST(MigrationFileTest, AnotherDocumentOrOneThatDoesNotParseIsNoManifest) {
        const MigrationRegistry registry = RegistryOf({kMarkA});
        EXPECT_FALSE(Migrate::ProcessManifest("project.xml", "<project><build/></project>", registry).has_value());
        EXPECT_FALSE(Migrate::ProcessManifest("project.xml", "<SceneManager startScene=\"Main\"/>", registry).has_value());
        EXPECT_FALSE(Migrate::ProcessManifest("project.xml", "<project startScene=\"Main\">", registry).has_value());
    }

}  // namespace BECore::Tests
