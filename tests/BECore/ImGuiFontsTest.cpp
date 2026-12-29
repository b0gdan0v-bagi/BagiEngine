#include <BECore/FileSystem/FileSystem.h>
#include <BECore/Logger/LogEvent.h>
#include <BECore/Text/Font.h>
#include <BECore/Text/FontCheck.h>
#include <Common/DamagedFont.h>
#include <Common/EngineEnvironment.h>
#include <Common/LogRecorder.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Fuzz/FuzzFontSeeds.h>
#include <Fuzz/FuzzSeeds.h>
#include <Widgets/Icons/IconsLucide.h>
#include <Widgets/ImGuiFonts.h>
#include <Widgets/ImGuiStbTrueType.h>
#include <cmath>
#include <imgui.h>
#include <imgui_internal.h>

namespace BECore::Tests {

    namespace {

        constexpr float kNaN = std::numeric_limits<float>::quiet_NaN();
        /// The order of the sources of the UI font: Inter first, Lucide merged after it
        constexpr unsigned int kTextSourceIdx = 0;
        constexpr unsigned int kIconSourceIdx = 1;

        /// The four files of the editor, in the order of ImGuiFontBuffers
        Array<const char*, 4> FontPaths() {
            const ImGuiFontPaths paths;
            return {paths.ui, paths.heading, paths.icons, paths.mono};
        }

        /// Writes a damaged copy of every font of the engine at the same path below @p root
        void WriteDamagedFonts(const Path& root) {
            for (const char* path : FontPaths()) {
                const Vector<uint8_t> bytes = DamageFont(ReadFileBytes(Path(BagiContentRoots::kEngine) / path));
                WriteFile(root / path, StringView(reinterpret_cast<const char*>(bytes.data()), bytes.size()));
            }
        }

        /// The bytes of the engine's file as the loader gets them: the check may rewrite what it accepts
        Vector<uint8_t> CheckedEngineFont(const char* path) {
            Vector<uint8_t> bytes = ReadFileBytes(Path(BagiContentRoots::kEngine) / path);
            EXPECT_TRUE(CheckFontData(Span<uint8_t>(bytes.data(), bytes.size())).has_value()) << path;
            return bytes;
        }

        /// The file name that a log line about @p path holds
        StringView FileName(const char* path) {
            const StringView text(path);
            return text.substr(text.find_last_of('/') + 1);
        }

        /// A context of its own, with no backend: the atlas takes the fonts and nothing rasterizes them
        class ImGuiFontsTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                ImGui::CreateContext();
            }

            void TearDown() override {
                // The context goes first: its atlas reads the buffers
                ImGui::DestroyContext();
                SetActiveImGuiFonts({});
            }

            /// The seed font as the mono font of the editor, read by the loader from a project of its own, as a project's font reaches ImGui
            ImFont* LoadProjectFont(Fuzz::FuzzBytes bytes) {
                EXPECT_TRUE(CheckFontData(Span<uint8_t>(bytes.data(), bytes.size())).has_value()) << "the case is about a file that the check accepts";
                const TestTempFolder project("imguifonts_seed");
                WriteFile(project.Root() / kSeedPath, StringView(reinterpret_cast<const char*>(bytes.data()), bytes.size()));
                FileSystem files;
                files.AddContentRoot(Path(BagiContentRoots::kEngine));
                files.AddContentRoot(project.Root());
                files.Initialize();
                ImGuiFontPaths paths;
                paths.mono = kSeedPath;
                return LoadImGuiFonts(ImGui::GetIO(), buffers, files, paths).mono;
            }

            /// Adds @p bytes, which the atlas reads until the context goes, as a font of its own
            ImFont* AddFont(Fuzz::FuzzBytes& bytes) {
                ImFontConfig config;
                config.FontDataOwnedByAtlas = false;
                return ImGui::GetIO().Fonts->AddFontFromMemoryTTF(bytes.data(), static_cast<int>(bytes.size()), kMonoFontSize, &config);
            }

            ImGuiFontBuffers buffers;

        private:
            static constexpr const char* kSeedPath = "assets/fonts/seed.ttf";
        };

        /// The glyph of @p codepoint at the size of the mono font, null when the font has none
        const ImFontGlyph* BakeGlyph(ImFont& font, ImWchar codepoint) {
            ImFontBaked* const baked = font.GetFontBaked(kMonoFontSize);
            return baked != nullptr ? baked->FindGlyphNoFallback(codepoint) : nullptr;
        }

    }  // namespace

    TEST(FontScaleForTest, TheUserScaleIsTheDisplayScaleOverThePixelDensity) {
        EXPECT_FLOAT_EQ(FontScaleFor(1.0f, 1.0f), 1.0f);
        EXPECT_FLOAT_EQ(FontScaleFor(2.0f, 2.0f), 1.0f);
        EXPECT_FLOAT_EQ(FontScaleFor(1.5f, 1.0f), 1.5f);
        EXPECT_FLOAT_EQ(FontScaleFor(1.0f, 2.0f), 0.5f);
    }

    TEST(FontScaleForTest, ANumberThatCannotBeAScaleGivesOne) {
        EXPECT_FLOAT_EQ(FontScaleFor(0.0f, 1.0f), 1.0f);
        EXPECT_FLOAT_EQ(FontScaleFor(1.0f, 0.0f), 1.0f);
        EXPECT_FLOAT_EQ(FontScaleFor(kNaN, 1.0f), 1.0f);
        EXPECT_FLOAT_EQ(FontScaleFor(1.0f, kNaN), 1.0f);
        EXPECT_FLOAT_EQ(FontScaleFor(-2.0f, 1.0f), 1.0f);
        EXPECT_FLOAT_EQ(FontScaleFor(std::numeric_limits<float>::infinity(), 1.0f), 1.0f);
    }

    TEST_F(ImGuiFontsTest, TheLoaderGivesTheTextFontWithIconsAndTheMonoFont) {
        const ImGuiFonts fonts = LoadImGuiFonts(ImGui::GetIO(), buffers);

        ASSERT_NE(fonts.ui, nullptr);
        ASSERT_NE(fonts.mono, nullptr);
        EXPECT_NE(fonts.ui, fonts.mono);
        EXPECT_EQ(fonts.ui->Sources.Size, 2);
        EXPECT_EQ(fonts.mono->Sources.Size, 1);
        EXPECT_FLOAT_EQ(fonts.ui->LegacySize, kUiFontSize);
        EXPECT_FLOAT_EQ(fonts.mono->LegacySize, kMonoFontSize);
        EXPECT_FALSE(buffers.ui.empty());
        EXPECT_FALSE(buffers.icons.empty());
        EXPECT_FALSE(buffers.mono.empty());
    }

    TEST_F(ImGuiFontsTest, TheTextFontIsTheDefaultOfTheContext) {
        const ImGuiFonts fonts = LoadImGuiFonts(ImGui::GetIO(), buffers);

        ASSERT_NE(fonts.ui, nullptr);
        EXPECT_EQ(ImGui::GetIO().Fonts->Fonts[0], fonts.ui);
    }

    TEST_F(ImGuiFontsTest, TheHeadingFontHasTheIconsOfLucideAndIsNotTheDefault) {
        const ImGuiFonts fonts = LoadImGuiFonts(ImGui::GetIO(), buffers);

        ASSERT_NE(fonts.heading, nullptr);
        EXPECT_NE(fonts.heading, fonts.ui);
        EXPECT_NE(ImGui::GetIO().Fonts->Fonts[0], fonts.heading);
        ASSERT_EQ(fonts.heading->Sources.Size, 2);
        ImFontBaked* baked = fonts.heading->GetFontBaked(kUiFontSize);
        ASSERT_NE(baked, nullptr);
        const ImFontGlyph* icon = baked->FindGlyph(static_cast<ImWchar>(ICON_MIN_LC));
        ASSERT_NE(icon, nullptr);
        EXPECT_EQ(icon->SourceIdx, kIconSourceIdx);
    }

    TEST_F(ImGuiFontsTest, AMissingHeadingFileLeavesNoHeadingFontAndAScopeThatDoesNothing) {
        ImGuiFontPaths paths;
        paths.heading = "assets/fonts/NoSuchHeading.ttf";

        const ImGuiFonts fonts = LoadImGuiFonts(ImGui::GetIO(), buffers, paths);
        SetActiveImGuiFonts(fonts);

        EXPECT_NE(fonts.ui, nullptr);
        EXPECT_EQ(fonts.heading, nullptr);
        const int depth = ImGui::GetCurrentContext()->FontStack.Size;
        const ScopedHeadingFont scope;
        EXPECT_EQ(ImGui::GetCurrentContext()->FontStack.Size, depth);
    }

    TEST_F(ImGuiFontsTest, EveryLucideCodepointOfTheHeaderIsDrawnFromTheIconSource) {
        ImGuiIO& io = ImGui::GetIO();
        const ImGuiFonts fonts = LoadImGuiFonts(io, buffers);

        ASSERT_NE(fonts.ui, nullptr);
        ASSERT_NE(fonts.mono, nullptr);

        // A font of its own with only the icon file says which codepoints Lucide has
        ImFontConfig iconOnlyConfig;
        iconOnlyConfig.FontDataOwnedByAtlas = false;
        ImFont* iconOnly = io.Fonts->AddFontFromMemoryTTF(buffers.icons.data(), static_cast<int>(buffers.icons.size()), kUiFontSize, &iconOnlyConfig);
        ASSERT_NE(iconOnly, nullptr);

        // Inter has glyphs of its own in the private use area, on the codepoints of Lucide: the first source that has a
        // codepoint wins, so the merge must keep Inter away from the span
        ImFontBaked* baked = fonts.ui->GetFontBaked(kUiFontSize);
        ASSERT_NE(baked, nullptr);
        int lucideCodepoints = 0;
        for (unsigned int codepoint = ICON_MIN_LC; codepoint <= ICON_MAX_LC; ++codepoint) {
            if (!iconOnly->IsGlyphInFont(static_cast<ImWchar>(codepoint))) {
                continue;
            }
            ++lucideCodepoints;
            const ImFontGlyph* glyph = baked->FindGlyph(static_cast<ImWchar>(codepoint));
            ASSERT_NE(glyph, nullptr) << "U+" << std::hex << codepoint;
            EXPECT_EQ(glyph->SourceIdx, kIconSourceIdx) << "U+" << std::hex << codepoint << " is not drawn from Lucide";
        }
        EXPECT_GT(lucideCodepoints, 1000);
    }

    TEST_F(ImGuiFontsTest, TheTextOfTheUiFontStaysWithInterAndTheMonoFontHasNoIcons) {
        const ImGuiFonts fonts = LoadImGuiFonts(ImGui::GetIO(), buffers);

        ASSERT_NE(fonts.ui, nullptr);
        ASSERT_NE(fonts.mono, nullptr);
        ImFontBaked* baked = fonts.ui->GetFontBaked(kUiFontSize);
        ASSERT_NE(baked, nullptr);
        for (const unsigned int codepoint : {0x0041u, 0x0061u, 0x0416u, 0x0436u}) {
            const ImFontGlyph* glyph = baked->FindGlyph(static_cast<ImWchar>(codepoint));
            ASSERT_NE(glyph, nullptr) << "U+" << std::hex << codepoint;
            EXPECT_EQ(glyph->SourceIdx, kTextSourceIdx) << "U+" << std::hex << codepoint;
        }
        EXPECT_TRUE(fonts.mono->IsGlyphInFont(static_cast<ImWchar>(0x0416)));
        EXPECT_FALSE(fonts.mono->IsGlyphInFont(static_cast<ImWchar>(ICON_MIN_LC)));
    }

    TEST_F(ImGuiFontsTest, AMissingTextFileLeavesNoTextFontAndNoCrash) {
        ImGuiFontPaths paths;
        paths.ui = "assets/fonts/NoSuchFont.ttf";

        const ImGuiFonts fonts = LoadImGuiFonts(ImGui::GetIO(), buffers, paths);

        EXPECT_EQ(fonts.ui, nullptr);
        ASSERT_NE(fonts.mono, nullptr);
        EXPECT_TRUE(buffers.ui.empty());
        ASSERT_FALSE(ImGui::GetIO().Fonts->Fonts.empty());
        EXPECT_NE(ImGui::GetIO().Fonts->Fonts[0], fonts.mono) << "the mono font is not the default of the context";
    }

    TEST_F(ImGuiFontsTest, AMissingIconFileLeavesTheTextFontWithOneSource) {
        ImGuiFontPaths paths;
        paths.icons = "assets/fonts/NoSuchIcons.ttf";

        const ImGuiFonts fonts = LoadImGuiFonts(ImGui::GetIO(), buffers, paths);

        ASSERT_NE(fonts.ui, nullptr);
        EXPECT_EQ(fonts.ui->Sources.Size, 1);
    }

    TEST_F(ImGuiFontsTest, AMissingMonoFileLeavesNoMonoFont) {
        ImGuiFontPaths paths;
        paths.mono = "assets/fonts/NoSuchMono.ttf";

        const ImGuiFonts fonts = LoadImGuiFonts(ImGui::GetIO(), buffers, paths);

        EXPECT_NE(fonts.ui, nullptr);
        EXPECT_EQ(fonts.mono, nullptr);
    }

    TEST_F(ImGuiFontsTest, ARefusedFontOfAProjectGivesWayToTheEngineFileWithOneWarning) {
        const TestTempFolder project("imguifonts_project");
        WriteDamagedFonts(project.Root());
        FileSystem files;
        files.AddContentRoot(Path(BagiContentRoots::kEngine));
        files.AddContentRoot(project.Root());
        files.Initialize();
        const LogRecorder log;

        const ImGuiFonts fonts = LoadImGuiFonts(ImGui::GetIO(), buffers, files);
        LogEvent::Flush();

        const Array<const Vector<uint8_t>*, 4> loaded = {&buffers.ui, &buffers.heading, &buffers.icons, &buffers.mono};
        const Array<const char*, 4> paths = FontPaths();
        for (size_t i = 0; i < paths.size(); ++i) {
            EXPECT_TRUE(*loaded[i] == CheckedEngineFont(paths[i])) << paths[i] << " is not the engine's file";
            EXPECT_EQ(log.Count(LogLevel::Warning, {"ImGuiFonts", FileName(paths[i]), "units per em"}), 1u) << paths[i];
        }
        EXPECT_EQ(log.Count(LogLevel::Error, {"ImGuiFonts"}), 0u);
        ASSERT_NE(fonts.ui, nullptr);
        ASSERT_NE(fonts.heading, nullptr);
        EXPECT_NE(fonts.mono, nullptr);
        EXPECT_EQ(fonts.ui->Sources.Size, 2);
    }

    TEST_F(ImGuiFontsTest, WithNoSoundFileOfAFontItIsLeftOutAndTheBuiltInFontStands) {
        const TestTempFolder engine("imguifonts_engine");
        const TestTempFolder project("imguifonts_project");
        WriteDamagedFonts(engine.Root());
        WriteDamagedFonts(project.Root());
        FileSystem files;
        files.AddContentRoot(engine.Root());
        files.AddContentRoot(project.Root());
        files.Initialize();
        const LogRecorder log;

        const ImGuiFonts fonts = LoadImGuiFonts(ImGui::GetIO(), buffers, files);
        LogEvent::Flush();

        EXPECT_EQ(fonts.ui, nullptr);
        EXPECT_EQ(fonts.heading, nullptr);
        EXPECT_EQ(fonts.mono, nullptr);
        EXPECT_TRUE(buffers.ui.empty() && buffers.heading.empty() && buffers.icons.empty() && buffers.mono.empty());
        EXPECT_EQ(ImGui::GetIO().Fonts->Fonts.Size, 1) << "the built-in font";
        for (const char* path : FontPaths()) {
            EXPECT_EQ(log.Count(LogLevel::Error, {"ImGuiFonts", FileName(path)}), 1u) << path;
        }
    }

    // This is the case that shows imgui_draw.cpp compiles <Widgets/ImGuiStbTrueType.h>: the parser alone answers glyph 2000, and an ImGui update
    // that drops IMGUI_STB_TRUETYPE_FILENAME makes it red
    TEST_F(ImGuiFontsTest, ACodeMappedToAGlyphTheFontDoesNotHaveIsNotInTheFont) {
        Fuzz::FontSeed seed = Fuzz::MakeFontSeed();
        seed.cmap = Fuzz::MakeSegmentCharacterMap({{'A', 'A', 1}, {'Z', 'Z', 2000}});

        ImFont* const font = LoadProjectFont(seed.Build());

        ASSERT_NE(font, nullptr);
        EXPECT_TRUE(font->IsGlyphInFont('A'));
        EXPECT_FALSE(font->IsGlyphInFont('Z'));
    }

    // The parser asserts on such a part, and ImGui's assert would end a Debug editor
    TEST_F(ImGuiFontsTest, ACompositePlacedByMatchingPointsIsDrawn) {
        constexpr size_t kFirstPartFlags = 10;
        constexpr uint16_t kArgumentsAreWords = 0x0001;  // without the flag that makes the arguments offsets
        Fuzz::FontSeed seed = Fuzz::MakeFontSeed();
        const Fuzz::FuzzBytes triangle = Fuzz::MakeSimpleGlyph({{{0, 0}, {300, 700}, {600, 0}}});
        Fuzz::FuzzBytes composite = Fuzz::MakeCompositeGlyph({{1, 0, 0}});
        Fuzz::PutFontU16(composite, kFirstPartFlags, kArgumentsAreWords);
        seed.SetGlyphs({triangle, triangle, Fuzz::FuzzBytes(), composite});

        ImFont* const font = LoadProjectFont(seed.Build());

        ASSERT_NE(font, nullptr);
        const ImFontGlyph* const glyph = BakeGlyph(*font, 'B');
        ASSERT_NE(glyph, nullptr);
        EXPECT_TRUE(glyph->Visible);
    }

    TEST_F(ImGuiFontsTest, AFontWithNoLineHeightIsDrawnAtABoundedScale) {
        constexpr size_t kAscender = 4;
        constexpr size_t kDescender = 6;
        Fuzz::FontSeed seed = Fuzz::MakeFontSeed();
        Fuzz::PutFontU16(seed.hhea, kAscender, 300);
        Fuzz::PutFontU16(seed.hhea, kDescender, 300);

        ImFont* const font = LoadProjectFont(seed.Build());

        ASSERT_NE(font, nullptr);
        const ImFontGlyph* const glyph = BakeGlyph(*font, 'A');
        ASSERT_NE(glyph, nullptr);
        EXPECT_TRUE(std::isfinite(glyph->AdvanceX));
        EXPECT_TRUE(glyph->Visible);
        // The header of a seed glyph names a box an em high, an em is twice the size at the floored line height, and rounding adds a pixel a side
        EXPECT_LE(glyph->Y1 - glyph->Y0, 2.0f * kMonoFontSize + 2.0f);
        EXPECT_TRUE(std::isfinite(font->GetFontBaked(kMonoFontSize)->Ascent));
    }

    TEST_F(ImGuiFontsTest, AGlyphWhoseHeaderNamesAHugeOrAnInvertedBoxDrawsNothing) {
        constexpr size_t kMinX = 2;
        constexpr size_t kMaxX = 6;
        Fuzz::FontSeed seed = Fuzz::MakeFontSeed();
        const Fuzz::FuzzBytes triangle = Fuzz::MakeSimpleGlyph({{{0, 0}, {300, 700}, {600, 0}}});
        Fuzz::FuzzBytes huge = triangle;
        Fuzz::PutFontU16(huge, kMaxX, 0x7FFF);
        Fuzz::FuzzBytes inverted = triangle;
        Fuzz::PutFontU16(inverted, kMinX, 600);
        Fuzz::PutFontU16(inverted, kMaxX, 0);
        seed.SetGlyphs({triangle, huge, Fuzz::FuzzBytes(), inverted});

        ImFont* const font = LoadProjectFont(seed.Build());

        ASSERT_NE(font, nullptr);
        for (const ImWchar codepoint : {ImWchar{'A'}, ImWchar{'B'}}) {
            const ImFontGlyph* const glyph = BakeGlyph(*font, codepoint);
            ASSERT_NE(glyph, nullptr);
            EXPECT_FALSE(glyph->Visible) << static_cast<char>(codepoint);
        }
    }

    TEST_F(ImGuiFontsTest, EverySeedOfTheFontFuzzTargetLoadsAndBakes) {
        Vector<Fuzz::FuzzSeedFile> seeds;
        Fuzz::AddFontSeeds(seeds);
        ASSERT_FALSE(seeds.empty());

        for (Fuzz::FuzzSeedFile& seed : seeds) {
            SCOPED_TRACE(seed.name.c_str());
            ASSERT_TRUE(CheckFontData(Span<uint8_t>(seed.bytes.data(), seed.bytes.size())).has_value());
            ImFont* const font = AddFont(seed.bytes);
            ASSERT_NE(font, nullptr);
            for (const ImWchar codepoint : {ImWchar{'A'}, ImWchar{'B'}}) {
                const ImFontGlyph* const glyph = BakeGlyph(*font, codepoint);
                ASSERT_NE(glyph, nullptr);
                EXPECT_TRUE(glyph->Visible) << static_cast<char>(codepoint);
            }
        }
        // The atlas reads the seeds, which end with this case
        ImGui::GetIO().Fonts->Clear();
    }

    // The box limit of the editor's parser is below the engine's: no glyph of a shipped font may fall to it
    TEST_F(ImGuiFontsTest, TheBoxLimitDropsNoGlyphOfAShippedFont) {
        constexpr float kEmPixels = 1000.0f;
        constexpr float kRounding = 2.0f;
        constexpr size_t kGlyphCountOffset = 4;
        Array<Vector<uint8_t>, 4> loaded;
        const Array<const char*, 4> paths = FontPaths();
        for (size_t i = 0; i < paths.size(); ++i) {
            SCOPED_TRACE(paths[i]);
            loaded[i] = CheckedEngineFont(paths[i]);
            const auto reference = Font::CreateFromMemory(PoolString::Intern(paths[i]), loaded[i]);
            ASSERT_EQ(reference->GetState(), ResourceState::Loaded);

            const uint32_t glyphs = FontNumber(loaded[i], FontTableOffset(loaded[i], "maxp") + kGlyphCountOffset, 2);
            ASSERT_GT(glyphs, 0u);
            for (uint32_t glyph = 0; glyph < glyphs; ++glyph) {
                const GlyphBox box = reference->GetGlyphBox(glyph, kEmPixels);
                EXPECT_LE(static_cast<float>(std::max(box.width, box.height)), kImGuiMaxGlyphEms * kEmPixels + kRounding) << "glyph " << glyph;
            }

            // And what ImGui makes of every character it can be asked for
            ImFont* const font = AddFont(loaded[i]);
            ASSERT_NE(font, nullptr);
            uint32_t drawn = 0;
            for (uint32_t codepoint = 1; codepoint <= IM_UNICODE_CODEPOINT_MAX; ++codepoint) {
                const uint32_t glyph = reference->FindGlyph(static_cast<char32_t>(codepoint));
                if (glyph == 0 || reference->GetGlyphBox(glyph, kMonoFontSize).Empty()) {
                    continue;
                }
                const ImFontGlyph* const baked = BakeGlyph(*font, static_cast<ImWchar>(codepoint));
                ASSERT_NE(baked, nullptr) << "U+" << std::hex << codepoint;
                EXPECT_TRUE(baked->Visible) << "U+" << std::hex << codepoint;
                ++drawn;
            }
            EXPECT_GT(drawn, 0u);
        }
        ImGui::GetIO().Fonts->Clear();
    }

    TEST_F(ImGuiFontsTest, TheMonoScopeDoesNothingWithoutAFont) {
        ASSERT_EQ(GetImGuiFonts().mono, nullptr);
        const int depth = ImGui::GetCurrentContext()->FontStack.Size;
        {
            const ScopedMonoFont scope;
            const ScopedMonoFont explicitNull(nullptr);
            EXPECT_EQ(ImGui::GetCurrentContext()->FontStack.Size, depth) << "a scope without a font pushes nothing";
        }
        EXPECT_EQ(ImGui::GetCurrentContext()->FontStack.Size, depth) << "and pops nothing";
    }

    TEST_F(ImGuiFontsTest, ActiveFontsAreSetAndCleared) {
        const ImGuiFonts fonts = LoadImGuiFonts(ImGui::GetIO(), buffers);
        SetActiveImGuiFonts(fonts);

        EXPECT_EQ(GetImGuiFonts().ui, fonts.ui);
        EXPECT_EQ(GetImGuiFonts().mono, fonts.mono);

        SetActiveImGuiFonts({});
        EXPECT_EQ(GetImGuiFonts().mono, nullptr);
    }

}  // namespace BECore::Tests
