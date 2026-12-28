#include <BECore/File/File.h>
#include <BECore/Renderer/Environment/EnvironmentBake.h>
#include <BECore/Renderer/Environment/EnvironmentFile.h>
#include <BECore/Renderer/Environment/HalfFloat.h>
#include <BECore/Renderer/Environment/RadianceImage.h>
#include <BECore/Renderer/Render3D/Renderer3DConstants.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <CoreSDL/SDLScreenshot.h>
#include <TextureCook/TextureFolderCook.h>
#include <cmath>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr uint32_t kSkyWidth = 64;
        constexpr uint32_t kSkyHeight = 32;
        constexpr uint32_t kFaceSide = 16;
        constexpr size_t kFaces = 6;
        constexpr const char* kFaceNames[kFaces] = {"px", "nx", "py", "ny", "pz", "nz"};

        struct Line {
            TextureCookAction action;
            String path;
            String reason;
        };

        /// The RGBE bytes of a linear colour, as the Radiance format stores it
        void AppendRgbe(String& out, float r, float g, float b) {
            const float largest = std::max({r, g, b});
            if (largest < 1e-30f) {
                out.append(4, '\0');
                return;
            }
            int exponent = 0;
            const float scale = std::frexp(largest, &exponent) * 256.0f / largest;
            out.push_back(static_cast<char>(static_cast<uint8_t>(r * scale)));
            out.push_back(static_cast<char>(static_cast<uint8_t>(g * scale)));
            out.push_back(static_cast<char>(static_cast<uint8_t>(b * scale)));
            out.push_back(static_cast<char>(static_cast<uint8_t>(exponent + 128)));
        }

        /// A flat-row Radiance file of a sky that is a different colour at every texel; @p bright is the red of the texel (3, 3)
        String HdrFile(uint32_t width, uint32_t height, float bright = 1.0f) {
            String file = Format("#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n-Y {} +X {}\n", height, width);
            for (uint32_t y = 0; y < height; ++y) {
                for (uint32_t x = 0; x < width; ++x) {
                    const float red = (x == 3 && y == 3) ? bright : 0.25f + 0.5f * static_cast<float>(x) / static_cast<float>(width);
                    AppendRgbe(file, red, 0.125f + 0.75f * static_cast<float>(y) / static_cast<float>(height), 0.0625f * static_cast<float>((x + y) % 5 + 1));
                }
            }
            return file;
        }

        String PngFile(uint8_t red, uint8_t green, uint8_t blue, uint32_t side = kFaceSide) {
            PixelBuffer picture{side, side, {}};
            for (uint32_t i = 0; i < side * side; ++i) {
                picture.rgba.insert(picture.rgba.end(), {red, green, blue, 255});
            }
            const auto png = EncodePng(picture, 0);
            EXPECT_TRUE(png.has_value());
            return png ? String(reinterpret_cast<const char*>(png->bytes.data()), png->bytes.size()) : String();
        }

        /// A temporary content root
        class Content {
        public:
            String PathOf(const char* name) const {
                return _folder.PathOf(name);
            }

            void File(const char* name, const String& content) const {
                _folder.Write(name, content);
            }

            /// `<skybox>` at assets/<folder>/sky.skybox.xml with six flat faces, a different colour each
            void Skybox(const char* folder, uint32_t side = kFaceSide) const {
                String xml = "<skybox";
                for (size_t i = 0; i < kFaces; ++i) {
                    xml += Format(" {}=\"{}.png\"", kFaceNames[i], kFaceNames[i]);
                    File(Format("game/assets/{}/{}.png", folder, kFaceNames[i]).c_str(),
                         PngFile(static_cast<uint8_t>(40 + 40 * i), static_cast<uint8_t>(255 - 40 * i), static_cast<uint8_t>(30 * i), side));
                }
                File(Format("game/assets/{}/sky.skybox.xml", folder).c_str(), xml + "/>");
            }

            bool Has(const char* name) const {
                return PathExists(PathOf(name));
            }

            Vector<uint8_t> Bytes(const char* name) const {
                return Tests::ReadFileBytes(PathOf(name));
            }

            /// The environment file at @p name; a failure fails the test
            Optional<EnvironmentData> Environment(const char* name) const {
                const Vector<uint8_t> bytes = Bytes(name);
                auto data = ReadEnvironmentFile({bytes.data(), bytes.size()});
                if (!data) {
                    ADD_FAILURE() << name << ": " << data.error().c_str();
                    return std::nullopt;
                }
                return std::move(*data);
            }

        private:
            TestTempFolder _folder{"texture_cook_env"};
        };

        Vector<Line> Cook(const Content& content, bool force = false) {
            Vector<Line> lines;
            const auto cooked =
                CookTextureFolders({{content.PathOf("game")}, force}, [&lines](const TextureCookFile& file) { lines.push_back({file.action, String(file.path), String(file.reason)}); });
            EXPECT_TRUE(cooked.has_value()) << (cooked ? "" : cooked.error().c_str());
            return lines;
        }

        /// What the cook said about the file at @p path (a picture or a source), in order
        Vector<Line> LinesOf(const Vector<Line>& lines, const String& path) {
            Vector<Line> found;
            for (const Line& line : lines) {
                if (line.path == path) {
                    found.push_back(line);
                }
            }
            return found;
        }

        TextureCookAction ActionOf(const Vector<Line>& lines, const String& path) {
            const Vector<Line> found = LinesOf(lines, path);
            EXPECT_EQ(found.size(), 1u) << path.c_str();
            return found.empty() ? TextureCookAction::KeptRgba8 : found.front().action;
        }

        Vec3 TexelAt(const EnvironmentData& data, uint32_t x, uint32_t y) {
            const size_t index = (static_cast<size_t>(y) * data.width + x) * kHdrImageComponents;
            return {HalfToFloat(data.texels[index]), HalfToFloat(data.texels[index + 1]), HalfToFloat(data.texels[index + 2])};
        }

        /// What the cook should have made of the bytes of a `.hdr`: the reader and the bake with the cook's levels
        EnvironmentData BakeOfHdr(const String& file) {
            const auto image = ReadRadianceImage({reinterpret_cast<const uint8_t*>(file.data()), file.size()}, 8192);
            EXPECT_TRUE(image.has_value());
            if (!image) {
                return {};
            }
            const auto baked = BakeEnvironment({image->width, image->height, image->texels}, {kEnvironmentMaxWidth, kEnvironmentLevels});
            EXPECT_TRUE(baked.has_value());
            return baked ? *baked : EnvironmentData{};
        }

    }  // namespace

    TEST(TextureCookEnvironmentTest, AHdrBecomesAnEnvFileThatIsTheBakeOfItsImage) {
        const Content content;
        const String hdr = HdrFile(kSkyWidth, kSkyHeight);
        content.File("game/assets/sky.hdr", hdr);

        const Vector<Line> lines = Cook(content);

        EXPECT_EQ(ActionOf(lines, content.PathOf("game/assets/sky.hdr")), TextureCookAction::Cooked);
        const Optional<EnvironmentData> data = content.Environment("game/assets/sky.hdr.env");
        ASSERT_TRUE(data.has_value());
        const EnvironmentData expected = BakeOfHdr(hdr);
        EXPECT_EQ(data->width, kSkyWidth);
        EXPECT_EQ(data->levelCount, kEnvironmentLevels);
        EXPECT_EQ(data->texels, expected.texels);
        EXPECT_EQ(data->irradiance, expected.irradiance);
    }

    TEST(TextureCookEnvironmentTest, ASkyboxOfSixPngsBecomesOneEnvironmentWhoseFacesAreWhereTheirAxesAre) {
        const Content content;
        content.Skybox("box");

        const Vector<Line> lines = Cook(content);

        EXPECT_EQ(ActionOf(lines, content.PathOf("game/assets/box/sky.skybox.xml")), TextureCookAction::Cooked);
        const Optional<EnvironmentData> data = content.Environment("game/assets/box/sky.skybox.xml.env");
        ASSERT_TRUE(data.has_value());
        EXPECT_EQ(data->width, 2 * kFaceSide);
        // The texel at an axis (a step inside the image where it sits on an edge) is the colour of that face in linear light
        const Vec2 axes[kFaces] = {EquirectUv({1.0f, 0.0f, 0.0f}), EquirectUv({-1.0f, 0.0f, 0.0f}), {0.3f, 0.0f}, {0.3f, 0.999f}, {0.04f, 0.5f}, EquirectUv({0.0f, 0.0f, -1.0f})};
        for (size_t i = 0; i < kFaces; ++i) {
            const Vec3 texel = TexelAt(*data, static_cast<uint32_t>(axes[i].x * static_cast<float>(data->width)), static_cast<uint32_t>(axes[i].y * static_cast<float>(data->height)));
            EXPECT_NEAR(texel.x, SrgbToLinear(static_cast<uint8_t>(40 + 40 * i)), 2e-3f) << kFaceNames[i];
            EXPECT_NEAR(texel.y, SrgbToLinear(static_cast<uint8_t>(255 - 40 * i)), 2e-3f) << kFaceNames[i];
        }
        // The pictures of the faces are cooked by the picture cook as ever
        EXPECT_EQ(ActionOf(lines, content.PathOf("game/assets/box/px.png")), TextureCookAction::Cooked);
    }

    TEST(TextureCookEnvironmentTest, ASecondRunChangesNothingUnlessAnInputChangedOrItIsForced) {
        const Content content;
        content.File("game/assets/sky.hdr", HdrFile(kSkyWidth, kSkyHeight));
        content.Skybox("box");
        const String hdr = content.PathOf("game/assets/sky.hdr");
        const String skybox = content.PathOf("game/assets/box/sky.skybox.xml");
        Cook(content);
        const Vector<uint8_t> first = content.Bytes("game/assets/sky.hdr.env");

        Vector<Line> lines = Cook(content);
        EXPECT_EQ(ActionOf(lines, hdr), TextureCookAction::UpToDate);
        EXPECT_EQ(ActionOf(lines, skybox), TextureCookAction::UpToDate);
        EXPECT_EQ(content.Bytes("game/assets/sky.hdr.env"), first);

        lines = Cook(content, true);
        EXPECT_EQ(ActionOf(lines, hdr), TextureCookAction::Cooked);
        EXPECT_EQ(content.Bytes("game/assets/sky.hdr.env"), first);

        // A changed image, a changed face and a damaged file are each cooked again
        content.File("game/assets/sky.hdr", HdrFile(kSkyWidth, kSkyHeight, 6.0f));
        content.File("game/assets/box/nz.png", PngFile(1, 2, 3));
        lines = Cook(content);
        EXPECT_EQ(ActionOf(lines, hdr), TextureCookAction::Cooked);
        EXPECT_EQ(ActionOf(lines, skybox), TextureCookAction::Cooked);
        EXPECT_NE(content.Bytes("game/assets/sky.hdr.env"), first);

        const Vector<uint8_t> whole = content.Bytes("game/assets/sky.hdr.env");
        content.File("game/assets/sky.hdr.env", String(reinterpret_cast<const char*>(whole.data()), whole.size() - 1));
        EXPECT_EQ(ActionOf(Cook(content), hdr), TextureCookAction::Cooked);
        EXPECT_EQ(content.Bytes("game/assets/sky.hdr.env"), whole);
    }

    TEST(TextureCookEnvironmentTest, AForeignFileInTheCookedPlaceIsRefusedAndKept) {
        const Content content;
        content.File("game/assets/sky.hdr", HdrFile(kSkyWidth, kSkyHeight));
        const String foreign = "an author's file";
        content.File("game/assets/sky.hdr.env", foreign);

        const Vector<Line> lines = Cook(content);

        const Vector<Line> found = LinesOf(lines, content.PathOf("game/assets/sky.hdr"));
        ASSERT_EQ(found.size(), 1u);
        EXPECT_EQ(found.front().action, TextureCookAction::Failed);
        EXPECT_NE(found.front().reason.find("not a file of the cook"), String::npos) << found.front().reason.c_str();
        EXPECT_EQ(content.Bytes("game/assets/sky.hdr.env"), Vector<uint8_t>(foreign.begin(), foreign.end()));
    }

    TEST(TextureCookEnvironmentTest, AnEnvFileOfADeletedSourceIsRemovedAndOnlyThatKind) {
        const Content content;
        content.File("game/assets/sky.hdr", HdrFile(kSkyWidth, kSkyHeight));
        Cook(content);
        ASSERT_TRUE(content.Has("game/assets/sky.hdr.env"));
        content.File("game/assets/author.hdr.env", "an author's file of a source that is not there");
        content.File("game/assets/notes.env", "no source of this name either");
        RemoveFileIfPresent(content.PathOf("game/assets/sky.hdr"));

        const Vector<Line> lines = Cook(content);

        const Vector<Line> found = LinesOf(lines, content.PathOf("game/assets/sky.hdr.env"));
        ASSERT_EQ(found.size(), 1u);
        EXPECT_EQ(found.front().action, TextureCookAction::Removed);
        EXPECT_FALSE(content.Has("game/assets/sky.hdr.env"));
        EXPECT_TRUE(content.Has("game/assets/author.hdr.env"));
        EXPECT_TRUE(content.Has("game/assets/notes.env"));
        EXPECT_EQ(lines.size(), 1u);
    }

    TEST(TextureCookEnvironmentTest, ASourceThatFailsIsALineWithItsReasonAndTheOthersGoOn) {
        const Content content;
        content.File("game/assets/a_good.hdr", HdrFile(kSkyWidth, kSkyHeight));
        content.File("game/assets/b_square.hdr", HdrFile(32, 32));
        content.File("game/assets/c_garbage.hdr", "this is no radiance file");
        content.Skybox("box");
        content.File("game/assets/box/pz.png", "not a picture");
        content.Skybox("odd");
        content.File("game/assets/odd/ny.png", PngFile(9, 9, 9, 8));
        content.Skybox("missing");
        content.File("game/assets/missing/sky.skybox.xml", "<skybox px=\"px.png\"/>");
        content.Skybox("escape");
        content.File("game/assets/escape/sky.skybox.xml", "<skybox px=\"../box/px.png\" nx=\"nx.png\" py=\"py.png\" ny=\"ny.png\" pz=\"pz.png\" nz=\"nz.png\"/>");
        content.Skybox("rooted");
        content.File("game/assets/rooted/sky.skybox.xml", "<skybox px=\"\\px.png\" nx=\"nx.png\" py=\"py.png\" ny=\"ny.png\" pz=\"pz.png\" nz=\"nz.png\"/>");
        content.File("game/assets/wrong.skybox.xml", "<not-a-skybox/>");

        const Vector<Line> lines = Cook(content);

        EXPECT_EQ(ActionOf(lines, content.PathOf("game/assets/a_good.hdr")), TextureCookAction::Cooked);
        EXPECT_TRUE(content.Has("game/assets/a_good.hdr.env"));
        const auto reasonOf = [&](const char* name) {
            const Vector<Line> found = LinesOf(lines, content.PathOf(name));
            EXPECT_EQ(found.size(), 1u) << name;
            if (found.empty()) {
                return String();
            }
            EXPECT_EQ(found.front().action, TextureCookAction::Failed) << name;
            EXPECT_FALSE(found.front().reason.empty()) << name;
            return found.front().reason;
        };
        EXPECT_NE(reasonOf("game/assets/b_square.hdr").find("twice"), String::npos);
        reasonOf("game/assets/c_garbage.hdr");
        EXPECT_NE(reasonOf("game/assets/box/sky.skybox.xml").find("'pz'"), String::npos);
        EXPECT_NE(reasonOf("game/assets/odd/sky.skybox.xml").find("'ny'"), String::npos);
        EXPECT_NE(reasonOf("game/assets/missing/sky.skybox.xml").find("'nx'"), String::npos);
        EXPECT_NE(reasonOf("game/assets/escape/sky.skybox.xml").find("'px'"), String::npos);
        // Refused by the rule, not for a missing file
        EXPECT_NE(reasonOf("game/assets/rooted/sky.skybox.xml").find("must be relative"), String::npos);
        reasonOf("game/assets/wrong.skybox.xml");
        EXPECT_FALSE(content.Has("game/assets/b_square.hdr.env"));
        EXPECT_FALSE(content.Has("game/assets/box/sky.skybox.xml.env"));
    }

    TEST(TextureCookEnvironmentTest, TheExitCodeIsOneForAFailedSourceAndZeroWithout) {
        const Content content;
        content.File("game/assets/sky.hdr", HdrFile(kSkyWidth, kSkyHeight));
        const auto run = [&] {
            const Vector<String> arguments = {content.PathOf("game")};
            return RunTextureCook({arguments.data(), arguments.size()}, [](StringView, bool) {});
        };
        EXPECT_EQ(run(), kTextureCookOk);
        content.File("game/assets/bad.hdr", "no");
        EXPECT_EQ(run(), kTextureCookFailed);
    }

}  // namespace BECore::Tests
