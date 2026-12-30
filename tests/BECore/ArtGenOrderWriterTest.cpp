#include <BECore/File/File.h>
#include <BECore/Utils/Base64.h>
#include <Common/JsonDoc.h>
#include <Common/PngBuilder.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/TempPath.h>
#include <Common/TestText.h>
#include <Widgets/ArtGen/Gpu/ArtGenOrderPictures.h>
#include <Widgets/ArtGen/Gpu/ArtGenOrderPng.h>
#include <Widgets/ArtGen/Gpu/ArtGenOrderWriter.h>
#include <random>
#ifndef _WIN32
#include <unistd.h>
#endif

namespace BECore::Tests {

    namespace {

        Path EngineArtGen() {
            return Path(__FILE__).Parent().Parent().Parent() / "tools" / "artgen";
        }

        Path FixtureFolder() {
            return EngineArtGen() / "tests" / "fixtures" / "order_cpp";
        }

        String Picture() {
            const Array<uint8_t, 4> rows{0, 80, 160, 255};
            return BuildPng(2, 2, 8, kPngGray, rows);
        }

        /// A picture that no compression makes small
        String Noise(uint32_t side, uint32_t channels) {
            std::mt19937 random(3);
            Vector<uint8_t> pixels(static_cast<size_t>(side) * side * channels);
            for (uint8_t& value : pixels) {
                value = static_cast<uint8_t>(random() & 0xFF);
            }
            const Vector<uint8_t> png = EncodeArtGenOrderPng(side, side, channels, pixels);
            return String(reinterpret_cast<const char*>(png.data()), png.size());
        }

        /// The body of an order: what follows the marker line
        String Body(const String& order) {
            const size_t line = order.find('\n');
            return line == String::npos ? String() : String(order.substr(line + 1));
        }

        class ArtGenOrderWriterTest : public ::testing::Test {
        protected:
            Path App() const {
                return Path(_folder.PathOf("app"));
            }

            /// A file of the project; `..` writes beside it
            void Put(StringView relative, StringView content) const {
                WriteFile(App() / relative, content);
            }

            /// A preset of the project on the engine's plain workflow, with @p more members after the required ones
            void PutPreset(StringView name, StringView more = {}) const {
                Put(Format("artgen/presets/{}.json", name), Format(R"({{"preset":1,"workflow":"sdxl_basic","prompt":"{{subject}}"{}}})", more));
            }

            ArtGenOrderRequest Request(StringView preset) const {
                ArtGenOrderRequest request;
                request.appRoot = App();
                request.engineRoot = EngineArtGen();
                request.app = "test_app";
                request.preset = String(preset);
                request.items.push_back({String(), String("a gem"), String()});
                return request;
            }

            /// The sentence @p request is refused with
            static String Refusal(const ArtGenOrderRequest& request) {
                const auto order = WriteArtGenOrder(request);
                EXPECT_FALSE(order.has_value());
                return order ? String() : order.error();
            }

            void SetUp() override {
                ASSERT_TRUE(CreateDirectories(App().View()).has_value());
            }

        private:
            TestTempFolder _folder{"artgen_order"};
        };

    }  // namespace

    // The golden file is what artgen.py writes of the same project: tools/artgen/tests/test_artgen_order.py holds Python to it too
    TEST_F(ArtGenOrderWriterTest, TheOrderOfAProjectIsThePythonWritersText) {
        ArtGenOrderRequest request;
        request.appRoot = FixtureFolder() / "app";
        request.engineRoot = EngineArtGen();
        request.app = "order_cpp";
        request.preset = "hero";
        request.items.push_back({String("gem_red"), String("a red gem"), String()});
        request.items.push_back({String("gem_blue"), String(" a blue \t gem\n"), String("sprite")});

        const auto golden = ReadTextFile((FixtureFolder() / "golden.order").View());
        ASSERT_TRUE(golden.has_value()) << golden.error().c_str();
        EXPECT_EQ(Require(WriteArtGenOrder(request)), *golden);
    }

    TEST_F(ArtGenOrderWriterTest, ADraftAndTheRunsReferenceTravelInTheOrdersOwnPreset) {
        Put("art/a.png", Picture());
        Put("art/b.png", Picture());
        ArtGenOrderRequest request = Request("My hero!");
        request.draft = R"({"preset":1,"workflow":"sdxl_basic","prompt":"old","reference":{"mode":"init","image":"missing.png"},"prompt":"{subject}"})";
        request.reference = ArtGenReference{String("style"), String((App() / "art" / "a.png").View()), 0.5, {String("art/b.png")}};
        request.app.clear();

        const JsonDoc body(StringView(Body(Require(WriteArtGenOrder(request)))));
        const auto root = body.Root();
        EXPECT_EQ(Require(Require(root.Find("app")).Text()), "app");
        EXPECT_EQ(Require(Require(root.Find("preset")).Text()), "My_hero_");
        EXPECT_EQ(Require(Require(root.Find("subject")).Text()), "a gem");
        const auto preset = Require(Require(root.Find("presets")).Find("My_hero_"));
        EXPECT_EQ(Require(Require(preset.Find("prompt")).Text()), "{subject}");
        const auto reference = Require(preset.Find("reference"));
        EXPECT_EQ(Require(Require(reference.Find("image")).Text()), "art/a.png");
        EXPECT_EQ(Require(Require(reference.Find("mode")).Text()), "style");
        const auto files = Require(root.Find("files"));
        EXPECT_EQ(files.Size(), 2u);
        EXPECT_TRUE(files.Find("art/a.png").has_value());
        EXPECT_TRUE(files.Find("art/b.png").has_value());
    }

    TEST_F(ArtGenOrderWriterTest, AnEnginePresetIsCarriedOnlyToHoldTheRunsReference) {
        Put("art/a.png", Picture());
        ArtGenOrderRequest request = Request("sprite");
        const String plain = Require(WriteArtGenOrder(request));
        EXPECT_FALSE(Contains(plain, "\"presets\""));
        EXPECT_FALSE(Contains(plain, "\"workflows\""));
        EXPECT_FALSE(Contains(plain, "\"files\""));

        request.reference = ArtGenReference{String("init"), String("art/a.png"), std::nullopt, {}};
        const JsonDoc body(StringView(Body(Require(WriteArtGenOrder(request)))));
        const auto preset = Require(Require(body.Root().Find("presets")).Find("sprite"));
        EXPECT_EQ(Require(Require(preset.Find("workflow")).Text()), "sdxl_cutout");
        EXPECT_TRUE(preset.Find("reference").has_value());
    }

    TEST_F(ArtGenOrderWriterTest, AModelIsOrderedFromAPictureWhoseOrderMayBeLarger) {
        const String picture = Noise(600, 1);
        Put("art/idol.png", picture);
        const String whole = Base64Encode(Span<const uint8_t>(reinterpret_cast<const uint8_t*>(picture.data()), picture.size()));
        ASSERT_GT(whole.size(), kMaxArtGenOrderBytes);

        // The run's reference, to an engine preset: the order's copy of it holds the reference, the engine's workflow stays behind
        ArtGenOrderRequest run = Request("model");
        run.reference = ArtGenReference{String("source"), String("art/idol.png"), std::nullopt, {}};
        const String ordered = Require(WriteArtGenOrder(run));
        const JsonDoc body{StringView(Body(ordered))};
        const auto reference = Require(Require(Require(body.Root().Find("presets")).Find("model")).Find("reference"));
        EXPECT_EQ(Require(Require(reference.Find("mode")).Text()), "source");
        EXPECT_EQ(Require(Require(Require(body.Root().Find("files")).Find("art/idol.png")).Text()), whole);
        EXPECT_FALSE(Contains(ordered, "\"workflows\""));

        // The preset's own reference, and a project's workflow for it
        for (const char* file : {"trellis2_model_source.json", "trellis2_model_source.inputs.json"}) {
            const auto engine = ReadTextFile((EngineArtGen() / "workflows" / file).View());
            ASSERT_TRUE(engine.has_value());
            Put(Format("artgen/workflows/{}", file), *engine);
        }
        Put("artgen/presets/idol.json", R"({"preset":1,"workflow":"trellis2_model","prompt":"{subject}","reference":{"mode":"source","image":"art/idol.png"}})");
        const JsonDoc own{StringView(Body(Require(WriteArtGenOrder(Request("idol")))))};
        EXPECT_EQ(Require(Require(Require(own.Root().Find("files")).Find("art/idol.png")).Text()), whole);
        EXPECT_TRUE(Require(own.Root().Find("workflows")).Find("trellis2_model_source").has_value());
    }

    TEST_F(ArtGenOrderWriterTest, APictureToMakeAModelFromIsHalvedOnlyOverTheServersLimit) {
        Put("art/big.png", Noise(1024, 1));
        ArtGenOrderRequest request = Request("model");
        request.reference = ArtGenReference{String("source"), String("art/big.png"), std::nullopt, {}};

        const String order = Require(WriteArtGenOrder(request));
        EXPECT_LE(order.size(), kMaxArtGenSourceOrderBytes);
        // Halved once, to what the server takes, not down to the CI's limit
        EXPECT_GT(order.size(), kMaxArtGenOrderBytes);
    }

    TEST_F(ArtGenOrderWriterTest, AReferenceOfAModeThePresetDoesNotTakeIsRefused) {
        Put("art/a.png", Picture());
        const auto refusal = [this](StringView preset, StringView mode) {
            ArtGenOrderRequest request = Request(preset);
            request.reference = ArtGenReference{String(mode), String("art/a.png"), std::nullopt, {}};
            return Refusal(request);
        };
        EXPECT_TRUE(Contains(refusal("sprite", "source"), "makes no 3D model"));
        EXPECT_TRUE(Contains(refusal("sfx", "source"), "makes no 3D model"));
        EXPECT_TRUE(Contains(refusal("sfx", "init"), "makes no picture"));
        EXPECT_TRUE(Contains(refusal("model", "init"), "takes only a 'source' picture"));

        // A preset's own reference is held to the same
        PutPreset("wrong", R"(,"reference":{"mode":"source","image":"art/a.png"})");
        EXPECT_TRUE(Contains(Refusal(Request("wrong")), "makes no 3D model"));
    }

    TEST_F(ArtGenOrderWriterTest, ASeedTravelsOnlyWhenTheRunHasOne) {
        ArtGenOrderRequest request = Request("sprite");
        EXPECT_FALSE(Contains(Require(WriteArtGenOrder(request)), "\"seed\""));
        request.seed = 0;
        EXPECT_TRUE(Contains(Require(WriteArtGenOrder(request)), "\"seed\":0"));
        request.seed = -1;
        EXPECT_TRUE(Contains(Refusal(request), "seed"));
    }

    TEST_F(ArtGenOrderWriterTest, ABigPictureIsMadeSmallerUntilTheOrderFits) {
        Put("art/big.png", Noise(600, 1));
        ArtGenOrderRequest request = Request("sprite");
        request.reference = ArtGenReference{String("init"), String("art/big.png"), std::nullopt, {}};

        const String order = Require(WriteArtGenOrder(request));
        EXPECT_LE(order.size(), kMaxArtGenOrderBytes);
        EXPECT_TRUE(Contains(order, "\"art/big.png\":\"iVBOR"));
    }

    TEST_F(ArtGenOrderWriterTest, ABigPictureIsEncodedInFullOnlyWhereItCanFitAndOnceForTheNextOrder) {
        const String picture = Noise(600, 1);
        Put("art/big.png", picture);
        ArtGenOrderPictureCache cache;
        ArtGenOrderRequest request = Request("sprite");
        request.reference = ArtGenReference{String("init"), String("art/big.png"), std::nullopt, {}};
        request.pictureCache = &cache;

        const String order = Require(WriteArtGenOrder(request));
        const uint32_t decodes = cache.GetDecodes();
        const uint32_t encodes = cache.GetEncodes();

        Vector<ArtGenOrderPicture> halved{{String("art/big.png"), Vector<uint8_t>(picture.begin(), picture.end()), 600, 600}};
        uint32_t halvings = 0;
        while (std::max(halved[0].width, halved[0].height) > kMinArtGenOrderShrunkSide) {
            ASSERT_TRUE(Require(HalveLargestArtGenOrderPicture(halved)));
            ++halvings;
        }
        const JsonDoc body{StringView(Body(order))};
        EXPECT_EQ(Require(Require(Require(body.Root().Find("files")).Find("art/big.png")).Text()), Base64Encode(halved[0].bytes));
        EXPECT_EQ(decodes, 1u);
        EXPECT_LT(encodes, halvings);

        EXPECT_EQ(Require(WriteArtGenOrder(request)), order);
        EXPECT_EQ(cache.GetDecodes(), decodes);
        EXPECT_EQ(cache.GetEncodes(), encodes);

        Put("art/big.png", Noise(700, 1));
        EXPECT_NE(Require(WriteArtGenOrder(request)), order);
        EXPECT_GT(cache.GetDecodes(), decodes);
    }

    TEST_F(ArtGenOrderWriterTest, AnOrderThatCannotBeMadeSmallEnoughIsRefused) {
        Put("art/noise.png", Noise(kMinArtGenOrderShrunkSide, 3));
        ArtGenOrderRequest request = Request("sprite");
        request.reference = ArtGenReference{String("init"), String("art/noise.png"), std::nullopt, {}};
        const String refusal = Refusal(request);
        EXPECT_TRUE(Contains(refusal, "left to make smaller"));
        EXPECT_TRUE(Contains(refusal, "art/noise.png 256x256"));
    }

    // A workflow of the project replaces the engine's of the same name, so it travels also when only the map of an engine one reaches it
    TEST_F(ArtGenOrderWriterTest, AProjectsWorkflowReachedThroughAReferenceMapTravels) {
        for (const char* file : {"sdxl_img2img_cutout.json", "sdxl_img2img_cutout.inputs.json"}) {
            const auto engine = ReadTextFile((EngineArtGen() / "workflows" / file).View());
            ASSERT_TRUE(engine.has_value());
            Put(Format("artgen/workflows/{}", file), *engine);
        }
        const JsonDoc body(StringView(Body(Require(WriteArtGenOrder(Request("sprite"))))));
        const auto workflows = Require(body.Root().Find("workflows"));
        EXPECT_EQ(workflows.Size(), 1u);
        EXPECT_TRUE(workflows.Find("sdxl_img2img_cutout").has_value());
    }

    TEST_F(ArtGenOrderWriterTest, OnlyAPictureInsideTheProjectIsSent) {
        WriteFile(App() / "art" / ".." / ".." / "outside.png", Picture());
        const String outside = String((App().Parent() / "outside.png").View());

        ArtGenOrderRequest run = Request("sprite");
        run.reference = ArtGenReference{String("init"), outside, std::nullopt, {}};
        EXPECT_TRUE(Contains(Refusal(run), "not inside the project"));
        run.reference->image = "//host/share/a.png";
        EXPECT_TRUE(Contains(Refusal(run), "network"));
        // Windows takes either separator. A device spelling of a picture of the project stands for a share here: no test reaches a host
        Put("art/kept.png", Picture());
        const String kept = String((App() / "art" / "kept.png").View());
        for (const StringView prefix : {StringView("/\\?\\"), StringView("\\/?/")}) {
            run.reference->image = Format("{}{}", prefix, kept);
            EXPECT_TRUE(Contains(Refusal(run), "network")) << String(prefix).c_str();
        }
        run.reference->image = "../outside.png";
        EXPECT_TRUE(Contains(Refusal(run), "cannot go into an order"));

        for (const StringView image : {StringView(outside), StringView("../outside.png"), StringView("art/../../outside.png")}) {
            PutPreset("p", Format(R"(,"reference":{{"mode":"init","image":"{}"}})", image));
            EXPECT_TRUE(Contains(Refusal(Request("p")), "cannot go into an order")) << String(image).c_str();
        }
    }

#ifndef _WIN32
    TEST_F(ArtGenOrderWriterTest, ALinkThatLeadsOutOfTheProjectIsNotFollowed) {
        const Path outside = App().Parent() / "outside";
        WriteFile(outside / "secret.png", Picture());
        WriteFile(outside / "secret.json", R"({"preset":1,"workflow":"sdxl_basic","prompt":"a key"})");
        Put("art/kept.png", Picture());
        ASSERT_EQ(symlink((outside / "secret.png").CStr(), (App() / "art" / "link.png").CStr()), 0);

        ArtGenOrderRequest request = Request("sprite");
        request.reference = ArtGenReference{String("init"), String("art/link.png"), std::nullopt, {}};
        EXPECT_TRUE(Contains(Refusal(request), "leads out of the project"));
        request.reference->image = String((App() / "art" / "link.png").View());
        EXPECT_TRUE(Contains(Refusal(request), "not inside the project"));

        ASSERT_TRUE(CreateDirectories((App() / "artgen" / "presets").View()).has_value());
        ASSERT_EQ(symlink((outside / "secret.json").CStr(), (App() / "artgen" / "presets" / "stolen.json").CStr()), 0);
        EXPECT_TRUE(Contains(Refusal(Request("stolen")), "leads out of the project"));
    }
#endif

    TEST_F(ArtGenOrderWriterTest, APictureMustBeAPngOrAJpeg) {
        Put("art/text.png", "just text");
        ArtGenOrderRequest request = Request("sprite");
        request.reference = ArtGenReference{String("init"), String("art/text.png"), std::nullopt, {}};
        EXPECT_TRUE(Contains(Refusal(request), "no PNG or JPEG"));
    }

    TEST_F(ArtGenOrderWriterTest, APresetTheMachineCannotRunIsRefused) {
        EXPECT_TRUE(Contains(Refusal(Request("sprite_gemini")), "gemini"));
        EXPECT_TRUE(Contains(Refusal(Request("nothing")), "no preset 'nothing'"));
        EXPECT_TRUE(Contains(Refusal(Request("../sprite")), "no preset name"));
        PutPreset("broken", R"(,"size":[0])");
        EXPECT_TRUE(Contains(Refusal(Request("broken")), "size"));
        Put("artgen/presets/climbing.json", R"({"preset":1,"workflow":"../../x","prompt":"p"})");
        EXPECT_TRUE(Contains(Refusal(Request("climbing")), "no usable workflow"));
    }

    TEST_F(ArtGenOrderWriterTest, TheObjectsAreHeldToTheRulesOfTheReader) {
        ArtGenOrderRequest request = Request("sprite");
        request.items.front().text = " \t ";
        EXPECT_TRUE(Contains(Refusal(request), "is empty"));
        request.items.front().text = "a\x01gem";
        EXPECT_TRUE(Contains(Refusal(request), "control character"));
        request.items.front().text = String(501, 'a');
        EXPECT_TRUE(Contains(Refusal(request), "501 characters"));

        request.items = {{String("gem"), String("a gem"), String()}, {String("Gem"), String("a gem"), String()}};
        EXPECT_TRUE(Contains(Refusal(request), "listed twice"));
        request.items = {{String("a/b"), String("a gem"), String()}};
        EXPECT_TRUE(Contains(Refusal(request), "name of an object"));
        request.items.clear();
        EXPECT_TRUE(Contains(Refusal(request), "needs a subject"));
    }

    TEST_F(ArtGenOrderWriterTest, MorePicturesThanAnOrderHoldsAreRefused) {
        ArtGenOrderRequest request = Request("sprite");
        request.items.clear();
        for (size_t i = 0; i <= kMaxArtGenOrderFiles; ++i) {
            const String name = Format("o{}", i);
            Put(Format("artgen/sketches/{}.png", name), Picture());
            request.items.push_back({name, String("a gem"), String()});
        }
        EXPECT_TRUE(Contains(Refusal(request), "more than 64 pictures"));
    }

}  // namespace BECore::Tests
