#include <BECore/Renderer/Shader/ShaderLibrary.h>
#include <BECore/Widgets/PanelAssets/PanelAssetLoader.h>
#include <BECore/Widgets/PanelAssets/PanelBinding.h>
#include <BECore/Widgets/PanelAssets/PanelBindingReader.h>
#include <BECore/Widgets/PanelAssets/PanelDataSources.h>
#include <BECore/Widgets/PanelAssets/PanelElements.h>
#include <Common/CookTestSupport.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/TestFiles.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/PanelAssets/IPanelModel.h>
#include <Widgets/Shaders/ShadersPanelModel.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kEditorTemplate = "code -g {file}:{line}";

        struct Launch {
            String launchTemplate;
            String file;
            uint32_t line = 0;
        };

    }  // namespace

    /// The Shaders panel's model over a library of its own that reads a temp layer, with a launcher that starts nothing
    class ShadersPanelModelTest : public ::testing::Test {
    protected:
        void SetUp() override {
            _tree.Write(0, "shaders/Tiny.shader", R"(<Shader source="Tiny.slang" vertexEntry="vsMain" fragmentEntry="fsMain"/>)");
            _tree.Write(0, "shaders/Tiny.slang", "// broken");
            Vector<String> findings;
            _library.Index(_tree.Sources(), nullptr, {}, findings);
            _source = String((_tree.SourceConfig(0) / "shaders/Tiny.slang").View());

            _model = New<ShadersPanelModel>();
            _model->SetSources(_library, _tree.Sources());
            _model->SetLauncher([this](StringView launchTemplate, const char* file, uint32_t line, String&) {
                _launches.push_back({String(launchTemplate), String(file), line});
                return true;
            });
            _model->Initialize();
        }

        /// One error of the compiler at line 3 of `Tiny.slang`, as the library keeps it
        void BreakTiny() {
            _library.ReportProblem("Tiny"_intern, {String(Format("config/shaders/Tiny.shader: slangc exited with 255: error[E30015]: undefined identifier\n --> {}:3:15\n", _source))});
            _model->Update();
        }

        const ShadersPanelView& View() const {
            return _model->GetView();
        }

        void Open(StringView location) {
            EXPECT_TRUE(_model->RunCommand("shaders.open", location));
        }

        CookTestTree _tree;
        ShaderLibrary _library;
        String _source;
        IntrusivePtr<ShadersPanelModel> _model;
        Vector<Launch> _launches;
    };

    TEST_F(ShadersPanelModelTest, AProblemIsARowWithItsPlaceAndGoesAwayWithTheFix) {
        EXPECT_TRUE(View().problems.empty());

        BreakTiny();

        EXPECT_FALSE(View().problems.empty());
        ASSERT_EQ(View().problems.size(), 1u);
        const ShaderProblemRow& row = View().problems.front();
        EXPECT_EQ(row.shader, "Tiny");
        EXPECT_EQ(row.place, "Tiny.slang:3");
        EXPECT_EQ(row.location, Format("{}:3", _source));
        EXPECT_EQ(row.message, "undefined identifier");
        EXPECT_TRUE(row.canOpen);

        _library.Refresh();
        _model->Update();

        EXPECT_TRUE(View().problems.empty());
        EXPECT_TRUE(View().problems.empty());
    }

    TEST_F(ShadersPanelModelTest, ALongMessageIsBrokenIntoLinesAndLosesNothing) {
        const String words = "the source of this shader is in no layer of the content and nothing else explains where to look for it";
        _library.ReportProblem("Tiny"_intern, {String(Format("config/shaders/Tiny.shader: {}", words))});
        _model->Update();

        const String& message = At(View().problems, 0).message;
        EXPECT_NE(message.find('\n'), String::npos);
        String joined = message;
        eastl::replace(joined.begin(), joined.end(), '\n', ' ');
        EXPECT_EQ(joined, words);
    }

    TEST_F(ShadersPanelModelTest, OpenStartsTheExternalEditorOfThePreferencesAtTheRowsFileAndLine) {
        EditorPreferencesChangedEvent preferences;
        preferences.externalEditor = String(kEditorTemplate);
        EditorPreferencesChangedEvent::Emit(preferences);
        BreakTiny();

        Open(Back(View().problems).location);

        ASSERT_EQ(_launches.size(), 1u);
        EXPECT_EQ(_launches[0].launchTemplate, kEditorTemplate);
        EXPECT_EQ(_launches[0].file, _source);
        EXPECT_EQ(_launches[0].line, 3u);
    }

    TEST_F(ShadersPanelModelTest, AnErrorThatNamesNoPlaceOpensTheDescriptor) {
        _library.ReportProblem("Tiny"_intern, {String("config/shaders/Tiny.shader: the build does not fit the engine's pipeline")});
        _model->Update();

        Open(At(View().problems, 0).location);

        ASSERT_EQ(_launches.size(), 1u);
        EXPECT_TRUE(StringView(_launches[0].file).ends_with("shaders/Tiny.shader")) << _launches[0].file.c_str();
        EXPECT_EQ(_launches[0].line, 1u);
    }

    TEST_F(ShadersPanelModelTest, OnlyARowOfTheListThatNamesAShaderFileIsOpened) {
        _tree.Write(0, "shaders/run.command", "");
        const String program((_tree.SourceConfig(0) / "shaders/run.command").View());
        _library.ReportProblem("Tiny"_intern, {String(Format("error[E1]: odd\n --> {}:1:1\n", program))});
        _model->Update();

        Open(At(View().problems, 0).location);
        Open(Format("{}:1", _source));
        Open("");

        EXPECT_FALSE(At(View().problems, 0).canOpen);
        EXPECT_TRUE(_launches.empty());
        EXPECT_FALSE(_model->RunCommand("fileChanges.rescan", ""));
    }

    TEST_F(ShadersPanelModelTest, UpdateDoesNotRebuildTheViewWhenNothingMoved) {
        BreakTiny();
        // The view is the object the asset binds to: a mark left in it survives an Update only if Update did not rebuild it
        static_cast<ShadersPanelView*>(_model->GetObject().Address())->problems[0].shader = "mark";

        _model->Update();

        EXPECT_EQ(At(View().problems, 0).shader, "mark");
    }

    /// A wrong field name in the shipped asset is only a `?` on the screen, which no load check finds
    TEST_F(ShadersPanelModelTest, EveryColumnOfTheShippedAssetReadsARow) {
        const Path asset = Path(__FILE__).Parent().Parent().Parent() / "config" / "panels" / "ShadersPanel.xml";
        const PanelLoadResult loaded = LoadPanelAsset(ReadFile(asset), PanelValidationContext{});
        ASSERT_TRUE(loaded.asset);
        BreakTiny();
        PanelDataSources sources;
        const PanelSourceHandle handle = sources.Register("shaders", [this] { return _model->GetObject(); });
        PanelBindingReader reader;

        size_t columns = 0;
        for (const IntrusivePtr<PanelElement>& element : loaded.asset->elements) {
            const PanelTable* table = element->Cast<PanelTable>();
            if (table == nullptr) {
                continue;
            }
            const PanelBinding list = *ParseBinding(table->source);
            for (const PanelColumn& column : table->columns) {
                String scratch;
                StringView text;
                bool flag = false;
                for (const String* field : {&column.field, &column.argument, &column.tooltipField}) {
                    if (!field->empty()) {
                        EXPECT_EQ(reader.ReadRowText(sources, list, 0, *field, scratch, text), PanelReadStatus::Ok) << field->c_str();
                    }
                }
                if (!column.enableField.empty()) {
                    EXPECT_EQ(reader.ReadRowBool(sources, list, 0, column.enableField, flag), PanelReadStatus::Ok) << column.enableField.c_str();
                }
                ++columns;
            }
        }
        EXPECT_GT(columns, 0u);
    }

}  // namespace BECore::Tests
