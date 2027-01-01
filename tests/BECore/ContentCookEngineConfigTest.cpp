// The engine's own `config/` folder through the cook: every file is cooked and reads equal, or is copied for a reason written down here. A new
// engine config file that is neither fails the test, so nobody ships a file that the cooked release path silently reads another way.

#include <BECore/Application/ApplicationConfig.h>
#include <BECore/Assert/AssertHandlers.h>
#include <BECore/Cook/ContentVerify.h>
#include <BECore/Logger/LoggerManager.h>
#include <BECore/Renderer/Shader/GlslEsProgram.h>
#include <BECore/Renderer/Shader/ShaderCache.h>
#include <BECore/ShaderTestSupport.h>
#include <Common/CookTestSupport.h>
#include <Common/Printers.h>
#include <Common/Require.h>

namespace BECore::Tests {

    namespace {

        struct ListedConfig {
            StringView stem;
            StringView reason;
        };

        /// Files a cook copies: no cooker reads them (a reflected type of the editor may mirror one, but the run-time reader is hand-written, so a `.bin` would replace the XML)
        constexpr Array<ListedConfig, 49> kCopied = {{
            {"TextConfig", "read by hand: the font and text settings of the text system (entry config-xmlnode-by-hand)"},
            {"EditorAgents", "read by hand and from the source XML only: the editor's list of agents, which a person's file of the same form is merged over"},
            {"UIConfig", "read by hand: the UI environment (entry config-xmlnode-by-hand)"},
            {"WidgetsConfig", "the editor widgets start their runtime in Initialize (ImGui, the user's preferences folder, a hardware monitor thread), which a cook would run; Play mode never reads "
                              "it and a build without the editor cannot read its types"},
            {"EditorConfig", "read by the editor's layout widget: Play mode never reads it and a build without the editor cannot read its type"},
            {"FileChangesPanel", "an editor-only panel asset read from XML so that its hot reload works (`WidgetsConfig` is the precedent); a pure `PanelAsset` has no cooker"},
            {"AppPanel", "an editor-only panel asset, like FileChangesPanel"},
            {"ShadersPanel", "an editor-only panel asset, like FileChangesPanel"},
            {"ConfigEditorPanel", "an editor-only panel asset, like FileChangesPanel"},
            {"ConsolePanel", "an editor-only panel asset, like FileChangesPanel"},
            {"TerminalChatPanel", "an editor-only panel asset, like FileChangesPanel"},
            {"NewChatPanel", "an editor-only panel asset, like FileChangesPanel"},
            {"McpConnectPanel", "an editor-only panel asset, like FileChangesPanel"},
            {"ProfilerPanel", "an editor-only panel asset, like FileChangesPanel"},
            {"PoolStringsPanel", "an editor-only panel asset, like FileChangesPanel"},
            {"PreferencesPanel", "an editor-only panel asset, like FileChangesPanel"},
            {"EditorDialogsPanel", "an editor-only panel asset, like FileChangesPanel"},
            {"AppDocumentsPanel", "an editor-only panel asset, like FileChangesPanel"},
            {"NewAppPanel", "an editor-only panel asset, like FileChangesPanel"},
            {"ProjectsPanel", "an editor-only panel asset, like FileChangesPanel"},
            {"SendProjectPanel", "an editor-only panel asset, like FileChangesPanel"},
            {"AttachPanel", "an editor-only panel asset, like FileChangesPanel"},
            {"SceneDialogsPanel", "an editor-only panel asset, like FileChangesPanel"},
            {"MainToolbarPanel", "an editor-only panel asset, like FileChangesPanel"},
            {"MainMenuPanel", "an editor-only panel asset, like FileChangesPanel"},
            {"ViewportToolbarPanel", "an editor-only panel asset, like FileChangesPanel"},
            {"PhoneBarPanel", "an editor-only panel asset, like FileChangesPanel"},
            {"SpriteLibraryPanel", "an editor-only panel asset, like FileChangesPanel"},
            {"SceneEditorToolbarPanel", "an editor-only panel asset, like FileChangesPanel"},
            {"SceneInspectorPanel", "an editor-only panel asset, like FileChangesPanel"},
            {"GeneratePanel", "an editor-only panel asset, like FileChangesPanel"},
            {"ArtInboxPanel", "an editor-only panel asset, like FileChangesPanel"},
            {"ArtSourcesPanel", "an editor-only panel asset, like FileChangesPanel"},
            {"AssetBrowserPanel", "an editor-only panel asset, like FileChangesPanel"},
            {"ExportPanel", "an editor-only panel asset, like FileChangesPanel"},
            {"ActivityPanel", "an editor-only panel asset, like FileChangesPanel"},
            {"FieldHelpPanel", "an editor-only panel asset, like FileChangesPanel"},
            {"StringTablePanel", "an editor-only panel asset, like FileChangesPanel"},
            {"ThemeEditorPanel", "an editor-only panel asset, like FileChangesPanel"},
            {"HistoryPanel", "an editor-only panel asset, like FileChangesPanel"},
            {"ScenesPanel", "an editor-only panel asset, like HistoryPanel"},
            {"SheetPanel", "an editor-only panel asset, like FileChangesPanel"},
            {"PhysicsPanel", "an editor-only panel asset, like FileChangesPanel"},
            {"ParticleEditorPanel", "an editor-only panel asset, like FileChangesPanel"},
            {"ScenariosPanel", "an editor-only panel asset, like FileChangesPanel"},
            {"TodoPanel", "an editor-only panel asset, like FileChangesPanel"},
            {"FieldHelpConfig", "editor data: the scene editor's field help reads the XML through the file system, so that a file written during the run is read at once"},
            {"ParticlePresets", "editor data: the particle editor reads the XML through the file system, so that a file written during the run is read at once"},
            {"SDLWindowConfig", "the path in ApplicationConfig names the .xml, and the window config is read by SDLWindowConfig::Deserialize from that file"},
        }};

        /// Files whose widget types only the application executable registers, so the executable of this test cannot read them: `<exe> --cook-verify`
        /// checks them (the ctest entry of each executable that has the widgets)
        constexpr Array<ListedConfig, 1> kApplicationOnly = {{
            {"PlayWidgetsConfig", "a WidgetList of widgets that only the application executable registers"},
        }};

        /// Cookers that no file of the engine's `config/` feeds: a game's file or a library the engine ships none of
        constexpr Array<StringView, 2> kWithoutShippedFile = {"AppsConfig", "TextureLibrary"};

        /// The descriptors of the engine's `config/shaders`: one per `ShaderIds` name, the two of the SDL GPU module and those of the stock materials
        constexpr Array<StringView, 63> kShippedShaders = {"Draw2D",
                                                           "Lit3DInstanced",
                                                           "Lit3DShadowedInstanced",
                                                           "ShadowDepth3DInstanced",
                                                           "ShadowDepth3DCutoutInstanced",
                                                           "ShadowDepth3DWindInstanced",
                                                           "Lit3DSurfaceInstanced",
                                                           "Lit3DSurfaceShadowedInstanced",
                                                           "Lit3DSurfaceFadeInstanced",
                                                           "Lit3DSurfaceShadowedFadeInstanced",
                                                           "ShadowDepth3DFadeInstanced",
                                                           "Lit3DSkinned",
                                                           "Lit3DSkinnedShadowed",
                                                           "ShadowDepth3DSkinned",
                                                           "Lit3DSkinnedFade",
                                                           "Lit3DSkinnedShadowedFade",
                                                           "Sky",
                                                           "Particle3D",
                                                           "TonemapAces",
                                                           "TonemapAgx",
                                                           "BloomThreshold",
                                                           "BloomDownsample",
                                                           "BloomUpsample",
                                                           "DepthOfFieldPrefilter",
                                                           "DepthOfFieldGather",
                                                           "DepthOfFieldFill",
                                                           "DepthOfFieldComposite",
                                                           "MotionBlurTileX",
                                                           "MotionBlurTileY",
                                                           "MotionBlurNeighbors",
                                                           "MotionBlurGather",
                                                           "Lit3DReflectInstanced",
                                                           "ScreenReflectionCopy",
                                                           "ScreenReflectionDownsample",
                                                           "Fxaa",
                                                           "ColorGradeLut",
                                                           "ColorGradeVignette",
                                                           "ColorGradeLutVignette",
                                                           "SceneDepthView",
                                                           "SceneNormalView",
                                                           "SceneMotionView",
                                                           "CameraMotion",
                                                           "TemporalResolve",
                                                           "TemporalSharpen",
                                                           "ObjectMotion",
                                                           "ObjectMotionSkinned",
                                                           "ObjectMotionWind",
                                                           "MotionReactive",
                                                           "MotionReactiveSkinned",
                                                           "MotionReactiveBillboard",
                                                           "Upscale",
                                                           "AmbientOcclusion",
                                                           "AmbientOcclusionBlur",
                                                           "ImGui",
                                                           "EmptyFragment",
                                                           "SpriteFlash",
                                                           "SpriteOutline",
                                                           "SpriteDissolve",
                                                           "SpriteGrayscale",
                                                           "Terrain",
                                                           "TerrainShadowed",
                                                           "Decal3D",
                                                           "Decal3DShadowed"};

        Path EngineConfig() {
            return Path(__FILE__).Parent().Parent().Parent() / "config";
        }

        template <typename T>
        bool IsListed(const T& list, StringView stem) {
            for (const auto& entry : list) {
                if constexpr (std::is_same_v<std::decay_t<decltype(entry)>, StringView>) {
                    if (entry == stem) {
                        return true;
                    }
                } else if (entry.stem == stem) {
                    return true;
                }
            }
            return false;
        }

        template <typename T>
        IntrusivePtr<T> ReadAs(ConfigManager& configs, StringView stem) {
            const auto reader = configs.CreateDeserializer(stem);
            EXPECT_NE(reader, nullptr) << String(stem).c_str();
            auto object = New<T>();
            if (reader) {
                const ValueLinkScope scope(stem);
                object->Deserialize(*reader);
                reader->FinishLoad();
                EXPECT_FALSE(reader->HasErrors());
            }
            return object;
        }

        /// The distinct type names of the uniform blocks in the GLSL ES text of both stages of @p shader
        Vector<StringView> UniformBlockNames(const CompiledShader& shader) {
            constexpr StringView kBlock = "layout(std140) uniform ";
            Vector<StringView> names;
            for (const ShaderStage stage : {ShaderStage::Vertex, ShaderStage::Fragment}) {
                const StringView glsl = shader.blobs.Text(ShaderForm::GlslEs, stage);
                for (size_t at = glsl.find(kBlock); at != StringView::npos; at = glsl.find(kBlock, at + 1)) {
                    const size_t start = at + kBlock.size();
                    const StringView name = glsl.substr(start, glsl.find_first_of("\r\n", start) - start);
                    if (std::find(names.begin(), names.end(), name) == names.end()) {
                        names.push_back(name);
                    }
                }
            }
            return names;
        }

    }  // namespace

    /// The engine's `config/` copied into layer 0 of a tree of its own, without the files of `kApplicationOnly`, cooked with the registry of the program
    class ContentCookEngineConfigTest : public ::testing::Test {
    protected:
        void SetUp() override {
            String error;
            // The shaders of the engine need slangc and spirv-cross to cook; a machine without them cooks the rest, and the shader case skips itself
            const bool withShaders = TestShaderTools() && !TestShaderTools()->spirvCross.empty();
            for (const Path& file : ListContentFiles(EngineConfig(), error)) {
                const String stem(PathStem(file.View()));
                _shipped.push_back(stem);
                if (!withShaders && file.View().starts_with("shaders/")) {
                    continue;
                }
                if (!IsListed(kApplicationOnly, stem)) {
                    _tree.Write(0, file.View(), ReadFile(EngineConfig() / file.View()));
                }
            }
            ASSERT_TRUE(error.empty()) << error.c_str();
            _cook = CookContent(_tree.Sources(), _tree.Out(), ContentCookRegistry::GetInstance(), &FindShaderToolPaths, &_shaderCache);
        }

        bool IsShipped(StringView stem) const {
            return std::find(_shipped.begin(), _shipped.end(), String(stem)) != _shipped.end();
        }

        CookTestTree _tree;
        /// Kept between runs, so the shaders are compiled once and not by every case
        ShaderCache _shaderCache{TestShaderCacheFolder()};
        Vector<String> _shipped;
        CookReport _cook;
    };

    TEST_F(ContentCookEngineConfigTest, EveryEngineConfigIsCookedAndEqualOrCopiedForAListedReason) {
        ASSERT_TRUE(_cook.Ok()) << _cook.ToText().c_str();
        const CookReport verified = VerifyCooked(_tree.Sources(), _tree.Out(), ContentCookRegistry::GetInstance());
        EXPECT_TRUE(verified.Ok()) << verified.ToText().c_str();

        for (const CookRow& row : verified.rows) {
            const String stem(Path(StringView(row.path)).Stem().View());
            if (row.outcome == CookOutcome::Copied) {
                EXPECT_TRUE(IsListed(kCopied, stem)) << row.path.c_str() << " is copied but no reader cooks it and no reason is listed here: register a cooker or list it";
            } else {
                EXPECT_FALSE(IsListed(kCopied, stem)) << row.path.c_str() << " is listed as copied but the cook cooks it: remove the entry";
            }
        }
        for (const ListedConfig& listed : kCopied) {
            EXPECT_TRUE(IsShipped(listed.stem)) << listed.stem.data() << " is listed as copied and the engine ships no such file: remove the entry";
        }
        EXPECT_GE(verified.Count(CookOutcome::Cooked), 6u);
    }

    TEST_F(ContentCookEngineConfigTest, EveryShippedShadersWgslKeepsToTwoBindGroups) {
        BAGI_SKIP_WITHOUT_SHADER_TOOLS();
        ASSERT_TRUE(_cook.Ok()) << _cook.ToText().c_str();
        CookedContent cooked(_tree.Out(), CookTestTree::kLayers);
        ShaderLibrary library;
        Vector<String> findings;
        library.LoadCooked(cooked.Files(), findings);

        constexpr StringView kGroup = "@group(";
        size_t groups = 0;
        for (const StringView name : kShippedShaders) {
            const CompiledShader& shader = Require(library.Find(PoolString::Intern(name)));
            for (const ShaderStage stage : {ShaderStage::Vertex, ShaderStage::Fragment}) {
                const StringView wgsl = shader.blobs.Text(ShaderForm::Wgsl, stage);
                for (size_t at = wgsl.find(kGroup); at != StringView::npos; at = wgsl.find(kGroup, at + 1)) {
                    const StringView group = wgsl.substr(at + kGroup.size(), 2);
                    EXPECT_TRUE(group == "0)" || group == "1)") << String(name).c_str() << " names group " << String(group).c_str();
                    ++groups;
                }
            }
        }
        EXPECT_GT(groups, 0u);
    }

    // A block that WebGL puts into the wrong slot shows only in a browser. Every cooked shader, so that a new descriptor is covered
    TEST_F(ContentCookEngineConfigTest, EveryShippedShadersGlslEsBlocksAreFoundInTheirSlots) {
        BAGI_SKIP_WITHOUT_SHADER_TOOLS();
        ASSERT_TRUE(_cook.Ok()) << _cook.ToText().c_str();
        CookedContent cooked(_tree.Out(), CookTestTree::kLayers);
        ShaderLibrary library;
        Vector<String> findings;
        library.LoadCooked(cooked.Files(), findings);

        size_t blocks = 0;
        for (const ShaderId id : library.GetNames()) {
            const CompiledShader& shader = Require(library.Find(id));
            const ShaderInterface declared = shader.reflection.ToInterface();
            size_t drawBlocks = 0;
            size_t frameBlocks = 0;
            testing::Message listed;
            for (const StringView block : UniformBlockNames(shader)) {
                ++(GlslEsBlockSlot(block) == ConstantsSlot::Draw ? drawBlocks : frameBlocks);
                listed << ' ' << String(block).c_str();
            }
            EXPECT_EQ(drawBlocks, declared.drawConstantsSize > 0 ? 1u : 0u) << shader.name.c_str() << ": blocks of the Draw slot among" << listed;
            EXPECT_LE(frameBlocks, declared.frameConstantsSize > 0 ? 1u : 0u) << shader.name.c_str() << ": blocks of the Frame slot among" << listed;
            blocks += drawBlocks + frameBlocks;
        }
        EXPECT_GT(blocks, 0u);
    }

    TEST_F(ContentCookEngineConfigTest, EveryShippedShaderIsCookedAndItsSourcesAreLeftOut) {
        Vector<String> listed(kShippedShaders.begin(), kShippedShaders.end());
        std::sort(listed.begin(), listed.end());
        EXPECT_EQ(listed, ShippedShaderNames()) << "kShippedShaders and config/shaders differ";
        BAGI_SKIP_WITHOUT_SHADER_TOOLS();
        ASSERT_TRUE(_cook.Ok()) << _cook.ToText().c_str();
        for (const StringView name : kShippedShaders) {
            EXPECT_EQ(Require(FindRow(_cook, 0, Format("shaders/{}.shader", name))).outcome, CookOutcome::Cooked) << String(name).c_str();
            EXPECT_TRUE(IsFile(_tree.OutConfig(0) / "shaders" / Format("{}.shaderbin", name))) << String(name).c_str();
        }
        for (const StringView source :
             {"Draw2D.slang",         "Lit3D.slang",           "ShadowDepth3D.slang", "ImGui.slang",        "EmptyFragment.slang",   "SpriteFlash.slang",     "SpriteOutline.slang",
              "SpriteDissolve.slang", "SpriteGrayscale.slang", "Fxaa.slang",          "ColorGrade.slang",   "Srgb.slangh",           "ShaderBindings.slangh", "LocalLights.slangh",
              "Pbr.slangh",           "Skinning.slangh",       "Sprite2D.slangh",     "Shadows.slangh",     "SceneDepthView.slang",  "SceneDepth.slangh",     "DepthOfField.slang",
              "DepthOfField.slangh",  "CameraMotion.slang",    "Motion.slangh",       "ObjectMotion.slang", "TemporalResolve.slang", "TemporalSharpen.slang", "Temporal.slangh",
              "MotionBlur.slang",     "MotionBlur.slangh",     "Decal3D.slang",       "LitShading.slangh"}) {
            EXPECT_EQ(Require(FindRow(_cook, 0, Format("shaders/{}", source))).outcome, CookOutcome::Skipped) << String(source).c_str();
        }
        const CookReport verified = VerifyCooked(_tree.Sources(), _tree.Out(), ContentCookRegistry::GetInstance());
        EXPECT_TRUE(verified.Ok()) << verified.ToText().c_str();
    }

    TEST_F(ContentCookEngineConfigTest, TheApplicationExecutableFilesAndTheRegistryAgree) {
        for (const ListedConfig& listed : kApplicationOnly) {
            const bool registered = ContentCookRegistry::GetInstance().Find(listed.stem) != nullptr;
            EXPECT_TRUE(registered) << listed.stem.data();
            EXPECT_TRUE(IsShipped(listed.stem)) << listed.stem.data() << " is not shipped";
        }
        for (const ContentCooker& cooker : ContentCookRegistry::GetInstance().All()) {
            EXPECT_TRUE(IsShipped(cooker.stem) || IsListed(kWithoutShippedFile, cooker.stem)) << cooker.stem.data() << " is registered and nothing feeds it: a stale registrar";
        }
    }

    TEST_F(ContentCookEngineConfigTest, TheApplicationConfigOfTheBinReadsStrictlyToTheSameConfig) {
        ASSERT_TRUE(_cook.Ok()) << _cook.ToText().c_str();
        SourceContent source(_tree);
        CookedContent cooked(_tree.Out(), CookTestTree::kLayers);
        ASSERT_TRUE(cooked.Configs().IsBinaryConfig("ApplicationConfig"));
        const auto fromXml = source.Configs().CreateDeserializer("ApplicationConfig");
        const auto fromBin = cooked.Configs().CreateDeserializer("ApplicationConfig");
        ASSERT_NE(fromXml, nullptr);
        ASSERT_NE(fromBin, nullptr);

        const ApplicationConfigLoad expected = LoadApplicationConfig(*fromXml);
        const ApplicationConfigLoad actual = LoadApplicationConfig(*fromBin);
        EXPECT_TRUE(expected.errors.empty());
        EXPECT_TRUE(actual.errors.empty());
        EXPECT_EQ(actual.config._type, expected.config._type);
        EXPECT_EQ(actual.config._renderer, expected.config._renderer);
        EXPECT_EQ(actual.config._path, expected.config._path);
        EXPECT_EQ(actual.config._mode, expected.config._mode);
        EXPECT_EQ(actual.config._control, expected.config._control);
        EXPECT_EQ(actual.config._controlPort, expected.config._controlPort);
        EXPECT_EQ(actual.config._manualClock, expected.config._manualClock);
        EXPECT_EQ(actual.config._headless, expected.config._headless);
        EXPECT_EQ(actual.config._taskFrameBudgetMs, expected.config._taskFrameBudgetMs);
        EXPECT_EQ(actual.config._fileWatch, expected.config._fileWatch);
        EXPECT_FALSE(expected.config._type.empty()) << "the file says something, so the comparison is not of two defaults";
    }

    TEST_F(ContentCookEngineConfigTest, TheLoggerAndAssertConfigsOfTheBinGiveTheSameSinksAndHandlersInTheSameOrder) {
        ASSERT_TRUE(_cook.Ok()) << _cook.ToText().c_str();
        SourceContent source(_tree);
        CookedContent cooked(_tree.Out(), CookTestTree::kLayers);

        const auto sinksFromXml = ReadAs<LoggerManager>(source.Configs(), "LoggerConfig");
        const auto sinksFromBin = ReadAs<LoggerManager>(cooked.Configs(), "LoggerConfig");
        ASSERT_FALSE(sinksFromXml->GetSinks().empty());
        ASSERT_EQ(sinksFromBin->GetSinks().size(), sinksFromXml->GetSinks().size());
        for (size_t i = 0; i < sinksFromXml->GetSinks().size(); ++i) {
            EXPECT_EQ(sinksFromBin->GetSinks()[i]->GetTypeMeta().typeName, sinksFromXml->GetSinks()[i]->GetTypeMeta().typeName) << "sink " << i;
        }

        const auto handlersFromXml = ReadAs<AssertHandlerManager>(source.Configs(), "AssertHandlersConfig");
        const auto handlersFromBin = ReadAs<AssertHandlerManager>(cooked.Configs(), "AssertHandlersConfig");
        ASSERT_FALSE(handlersFromXml->GetHandlers().empty());
        ASSERT_EQ(handlersFromBin->GetHandlers().size(), handlersFromXml->GetHandlers().size());
        for (size_t i = 0; i < handlersFromXml->GetHandlers().size(); ++i) {
            EXPECT_EQ(handlersFromBin->GetHandlers()[i]->GetTypeMeta().typeName, handlersFromXml->GetHandlers()[i]->GetTypeMeta().typeName) << "handler " << i;
        }
    }

    TEST_F(ContentCookEngineConfigTest, TheTextureLibraryAndAnAppsConfigOfAGameCookAndVerifyEqual) {
        _tree.Write(1, "TextureLibrary.xml", R"(<root><sprites>
  <sprite name="Plain" texturePath="assets/a.png"><srcRect x="1" y="2" w="3" h="4"/></sprite>
  <sprite name="Packed" texturePath="assets/atlas.png"><srcRect x="9" y="9" w="4" h="4"/>
    <atlas name="ui"><source texturePath="assets/d.png"><rect x="3" y="3" w="4" h="4"/></source><pack padding="2" sizeMode="Pot" maxSide="1024"/></atlas></sprite>
  <sprite texturePath="assets/nameless.png"/>
</sprites></root>)");
        _tree.Write(1, "AppsConfig.xml", R"(<root><defaultApp name="Chess"/></root>)");

        const CookReport cooked = CookContent(_tree.Sources(), _tree.Out(), ContentCookRegistry::GetInstance(), &FindShaderToolPaths, &_shaderCache);
        ASSERT_TRUE(cooked.Ok()) << cooked.ToText().c_str();
        const CookReport verified = VerifyCooked(_tree.Sources(), _tree.Out(), ContentCookRegistry::GetInstance());
        EXPECT_TRUE(verified.Ok()) << verified.ToText().c_str();
        ASSERT_NE(FindRow(verified, 1, "TextureLibrary.xml"), nullptr);
        EXPECT_EQ(FindRow(verified, 1, "TextureLibrary.xml")->outcome, CookOutcome::Cooked);
        ASSERT_NE(FindRow(verified, 1, "AppsConfig.xml"), nullptr);
        EXPECT_EQ(FindRow(verified, 1, "AppsConfig.xml")->outcome, CookOutcome::Cooked) << "the executable of this test links the Apps module";
    }

}  // namespace BECore::Tests
