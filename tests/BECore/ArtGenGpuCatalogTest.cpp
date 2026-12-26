#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Widgets/ArtGen/Gpu/ArtGenGpuCatalog.h>

namespace BECore::Tests {

    namespace {

        constexpr const char* kGraph = R"({"3": {"inputs": {"seed": 7, "steps": 20}}, "6": {"inputs": {"text": "a thing"}}})";
        constexpr const char* kInputs = R"({"kind": "audio", "seed": [["3", "seed"]], "steps": ["3", "steps"], "prompt": ["6", "text"], "output": "3"})";

        String Preset(StringView title, StringView workflow = "base") {
            return Format(R"({{"preset": 1, "title": "{}", "workflow": "{}", "prompt": "{{subject}}"}})", title, workflow);
        }

        const ArtGenPreset* Find(const Vector<ArtGenPreset>& presets, StringView name) {
            const auto found = std::find_if(presets.begin(), presets.end(), [name](const ArtGenPreset& preset) { return StringView(preset.name) == name; });
            return found != presets.end() ? &*found : nullptr;
        }

    }  // namespace

    class ArtGenGpuCatalogTest : public ::testing::Test {
    protected:
        void Put(const char* folder, const char* name, StringView text) {
            const Path path = Path(_folder.PathOf(folder));
            MakeDirectory(path);
            WriteFile(path / name, text);
        }

        void PutWorkflow(const char* folder) {
            Put(folder, "base.json", kGraph);
            Put(folder, "base.inputs.json", kInputs);
        }

        ArtGenGpuCatalog Read() const {
            return ReadArtGenGpuCatalog(Path(_folder.PathOf("game")), Path(_folder.PathOf("engine")));
        }

        TestTempFolder _folder{"artgen_gpu_catalog"};
    };

    TEST_F(ArtGenGpuCatalogTest, AProjectsFileStandsForTheStarterOfItsName) {
        PutWorkflow("engine/workflows");
        Put("engine/presets", "sprite.json", Preset("Starter"));
        Put("engine/presets", "coin.json", Preset("A starter of the engine alone"));
        Put("engine/presets", "icon.json", Preset("Hidden by the project's"));
        Put("game/artgen/presets", "sprite.json", Preset("Mine"));
        Put("game/artgen/presets", "icon.json", R"({"preset": 1, "provider": "gemini", "prompt": "{subject}"})");

        const ArtGenGpuCatalog catalog = Read();

        ASSERT_NE(Find(catalog.presets, "sprite"), nullptr);
        EXPECT_EQ(Find(catalog.presets, "sprite")->title, "Mine");
        EXPECT_EQ(Find(catalog.presets, "sprite")->source, "app");
        EXPECT_EQ(Find(catalog.presets, "sprite")->kind, "audio");
        ASSERT_NE(Find(catalog.presets, "coin"), nullptr);
        EXPECT_EQ(Find(catalog.presets, "coin")->source, "engine");
        // Another provider's preset is not the machine's to run, and the starter under it is not offered instead
        EXPECT_EQ(Find(catalog.presets, "icon"), nullptr);
    }

    TEST_F(ArtGenGpuCatalogTest, ABrokenPresetIsListedWithItsError) {
        PutWorkflow("engine/workflows");
        Put("game/artgen/workflows", "half.json", kGraph);
        Put("game/artgen/presets", "text.json", "not JSON");
        Put("game/artgen/presets", "lost.json", Preset("Lost", "nowhere"));
        Put("game/artgen/presets", "half.json", Preset("Half", "half"));
        Put("game/artgen/presets", "bare.json", R"({"preset": 1, "workflow": "base"})");

        const ArtGenGpuCatalog catalog = Read();

        for (const StringView name : {StringView("text"), StringView("lost"), StringView("half"), StringView("bare")}) {
            const ArtGenPreset* preset = Find(catalog.presets, name);
            ASSERT_NE(preset, nullptr) << String(name).c_str();
            EXPECT_FALSE(preset->error.empty()) << String(name).c_str();
        }
    }

    TEST_F(ArtGenGpuCatalogTest, AWorkflowOffersEveryNamedInputWithTheGraphsValue) {
        PutWorkflow("game/artgen/workflows");

        const ArtGenGpuCatalog catalog = Read();

        ASSERT_EQ(catalog.workflows.size(), 1u);
        const ArtGenWorkflow& workflow = catalog.workflows.front();
        EXPECT_EQ(workflow.error, "");
        EXPECT_EQ(workflow.kind, "audio");
        ASSERT_EQ(workflow.inputs.size(), 3u);
        const ArtGenWorkflowInput* seed = workflow.FindInput("seed");
        ASSERT_NE(seed, nullptr);
        EXPECT_TRUE(seed->defaultValue == ArtGenInputValue::FromNumber(7));
        EXPECT_EQ(workflow.FindInput("output"), nullptr);
    }

    TEST_F(ArtGenGpuCatalogTest, TheEnginesStartersAllRead) {
        const ArtGenGpuCatalog catalog = ReadArtGenGpuCatalog(Path(), Path(__FILE__).Parent().Parent().Parent() / "tools" / "artgen");

        ASSERT_NE(Find(catalog.presets, "sprite"), nullptr);
        for (const ArtGenPreset& preset : catalog.presets) {
            EXPECT_EQ(preset.error, "") << preset.name.c_str();
        }
        for (const ArtGenWorkflow& workflow : catalog.workflows) {
            EXPECT_EQ(workflow.error, "") << workflow.name.c_str();
        }
    }

}  // namespace BECore::Tests
