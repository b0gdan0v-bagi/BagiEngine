#include <Common/JsonDoc.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Widgets/ArtGen/Provider/ArtGenPrice.h>
#include <Widgets/ArtGen/Provider/ArtGenProvider.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    TEST(ArtGenProviderTest, ARowOfAPaidCloudProviderIsReadWhole) {
        const Vector<ArtGenProvider> providers =
            ReadArtGenProviders(JsonDoc(R"([{"name":"gemini","title":"Gemini","state":"no_key","reason":"no API key","model":"nano","workflows":false,)"
                                        R"("capabilities":{"kinds":["image"],"referenceModes":["init","style"],"referenceWeight":false,"maxReferences":14,"negative":false,)"
                                        R"("seedReproduces":false,"alphaOutput":true,"localSetup":false,"sizes":[[1024,1024],[2048,512]]},)"
                                        R"("inputs":{"width":{"default":1024},"thinking":{"default":"minimal","choices":["minimal","high"]}},)"
                                        R"("price":{"perImage":0.0412},"spend":{"today":0.25,"perRun":0.5,"perDay":2.0}}])"));
        ASSERT_EQ(providers.size(), 1u);
        const ArtGenProvider& gemini = providers[0];
        EXPECT_EQ(gemini.name, "gemini");
        EXPECT_EQ(gemini.title, "Gemini");
        EXPECT_EQ(gemini.state, "no_key");
        EXPECT_EQ(gemini.reason, "no API key");
        EXPECT_EQ(gemini.model, "nano");
        EXPECT_FALSE(gemini.usesWorkflows);
        const ArtGenCapabilities& can = gemini.capabilities;
        EXPECT_EQ(can.kinds, (Vector<String>{"image"}));
        EXPECT_EQ(can.referenceModes, (Vector<String>{"init", "style"}));
        EXPECT_EQ(can.maxReferences, 14);
        EXPECT_TRUE(can.alphaOutput);
        EXPECT_FALSE(can.localSetup || can.negative || can.referenceWeight || can.seedReproduces);
        ASSERT_EQ(can.sizes.size(), 2u);
        EXPECT_EQ(can.sizes[1].width, 2048);
        EXPECT_EQ(can.sizes[1].height, 512);
        ASSERT_EQ(gemini.inputs.size(), 2u);
        EXPECT_EQ(gemini.inputs[0].name, "thinking");
        ASSERT_EQ(gemini.inputs[0].choices.size(), 2u);
        EXPECT_EQ(gemini.inputs[1].defaultValue, ArtGenInputValue::FromInteger(1024));
        EXPECT_EQ(gemini.pricePerImage, Optional<double>(0.0412));
        const ArtGenSpend& spend = Require(gemini.spend);
        EXPECT_TRUE(spend.error.empty());
        EXPECT_DOUBLE_EQ(spend.today, 0.25);
        EXPECT_DOUBLE_EQ(spend.perRun, 0.5);
        EXPECT_DOUBLE_EQ(spend.perDay, 2.0);
    }

    TEST(ArtGenProviderTest, AFreeProviderHasNoPriceAndNoSpendAndMakesAnySize) {
        const Vector<ArtGenProvider> providers = ReadArtGenProviders(JsonDoc(R"([{"name":"comfyui","state":"ready","capabilities":{"kinds":["image","audio"],"localSetup":true,"negative":true}}])"));
        ASSERT_EQ(providers.size(), 1u);
        EXPECT_EQ(providers[0].title, "comfyui");
        EXPECT_TRUE(providers[0].usesWorkflows) << "a service that does not say it: the default provider has workflows";
        EXPECT_TRUE(providers[0].capabilities.localSetup);
        EXPECT_TRUE(providers[0].capabilities.sizes.empty());
        EXPECT_FALSE(providers[0].pricePerImage.has_value());
        EXPECT_FALSE(providers[0].spend.has_value());
    }

    TEST(ArtGenProviderTest, ASpendTheServiceCannotTellKeepsItsError) {
        const Vector<ArtGenProvider> providers = ReadArtGenProviders(JsonDoc(R"([{"name":"gemini","state":"ready","price":{"perImage":0.04},"spend":{"error":"the spend ledger is damaged"}}])"));
        ASSERT_EQ(providers.size(), 1u);
        EXPECT_FALSE(providers[0].usesWorkflows);
        EXPECT_EQ(Require(providers[0].spend).error, "the spend ledger is damaged");
    }

    TEST(ArtGenProviderTest, ABadRowIsLeftOutAndAWrongMemberReadsAsAbsent) {
        const Vector<ArtGenProvider> providers = ReadArtGenProviders(
            JsonDoc(R"([5,{"state":"ready"},{"name":""},{"name":7},)"
                    R"({"name":"odd","title":3,"state":["ready"],"capabilities":{"kinds":[1,"image"],"maxReferences":-2,"negative":"yes","sizes":[[64],[0,64],[64,"64"],[64,128]]},)"
                    R"("price":{"perImage":-1},"spend":{"today":0.1,"perRun":0.5}},)"
                    R"({"name":"odd","title":"the second of a name"}])"));
        ASSERT_EQ(providers.size(), 1u);
        const ArtGenProvider& odd = providers[0];
        EXPECT_EQ(odd.title, "odd");
        EXPECT_TRUE(odd.state.empty()) << "an unreadable state is not a ready one";
        EXPECT_EQ(odd.capabilities.kinds, (Vector<String>{"image"}));
        EXPECT_EQ(odd.capabilities.maxReferences, 0);
        EXPECT_FALSE(odd.capabilities.negative);
        ASSERT_EQ(odd.capabilities.sizes.size(), 1u);
        EXPECT_EQ(odd.capabilities.sizes[0].height, 128);
        EXPECT_FALSE(odd.pricePerImage.has_value());
        EXPECT_FALSE(odd.spend.has_value()) << "no zero is shown for an amount that was not said";
        EXPECT_TRUE(ReadArtGenProviders(JsonDoc(R"({"name":"comfyui"})")).empty());
    }

    namespace {

        String QuoteText(const ArtGenQuote& quote) {
            char text[kArtGenPriceTextSize];
            FormatArtGenQuote(quote, text, sizeof(text));
            return String(text);
        }

        /// Empty when the quote fits
        String OverText(const ArtGenQuote& quote, const ArtGenSpend& spend) {
            char text[kArtGenPriceTextSize];
            const bool over = FormatArtGenOverLimit(quote, spend, text, sizeof(text));
            EXPECT_EQ(over, text[0] != '\0');
            return String(text);
        }

        ArtGenQuote QuoteOf(double perFile, int32_t runs, int32_t files, int32_t extra = 0) {
            return ArtGenQuote{ArtGenUnitPrice{perFile, 0, false}, runs, files, extra, 0};
        }

    }  // namespace

    TEST(ArtGenPriceTest, AQuoteSaysTheBaseFilesAndTheMostWithTheExtraOnes) {
        EXPECT_EQ(QuoteText(QuoteOf(0.039, 1, 4)), "Up to $0.1560: 4 file(s) at up to $0.0390 each");
        EXPECT_EQ(QuoteText(QuoteOf(0.039, 1, 4, 2)), "Up to $0.1560: 4 file(s) at up to $0.0390 each, and up to 2 extra: $0.2340 in all");
        EXPECT_EQ(QuoteText(QuoteOf(0.039, 3, 4, 2)), "Up to $0.4680: 3 runs of 4 file(s) at up to $0.0390 each, and up to 2 extra per run: $0.7020 in all");
    }

    TEST(ArtGenPriceTest, APriceIsRoundedUpToAMillionthAsTheServiceCountsIt) {
        EXPECT_EQ(QuoteText(QuoteOf(0.1, 1, 3)), "Up to $0.3000: 3 file(s) at up to $0.1000 each") << "the noise of a binary float adds nothing";
        EXPECT_EQ(QuoteText(QuoteOf(0.0000001, 1, 1000)), "Up to $0.0010: 1000 file(s) at up to $0.0000 each") << "a part of a millionth counts as one";
    }

    TEST(ArtGenPriceTest, AQuoteSaysWhatItsFigureLeavesOut) {
        ArtGenQuote quote = QuoteOf(0.05, 1, 1);
        quote.unit.defaultSettings = true;
        EXPECT_NE(QuoteText(quote).find("default settings"), String::npos);
        EXPECT_EQ(QuoteText(quote).find("reference picture"), String::npos);
        quote.pictures = 1;
        EXPECT_NE(QuoteText(quote).find("may be higher"), String::npos);
        quote.unit.pictures = 1;
        EXPECT_EQ(QuoteText(quote).find("may be higher"), String::npos) << "the price counts the picture";
    }

    TEST(ArtGenPriceTest, TheRowOfASavedPresetCountsElseTheProvidersDefaultAndAFreeOneHasNoPrice) {
        ArtGenProvider paid;
        paid.pricePerImage = 0.05;
        const ArtGenUnitPrice saved = Require(ArtGenUnitPriceOf(Optional<double>(0.04), 2, &paid));
        EXPECT_DOUBLE_EQ(saved.perFile, 0.04);
        EXPECT_EQ(saved.pictures, 2);
        EXPECT_FALSE(saved.defaultSettings);

        const ArtGenUnitPrice unsaved = Require(ArtGenUnitPriceOf({}, 2, &paid));
        EXPECT_DOUBLE_EQ(unsaved.perFile, 0.05);
        EXPECT_EQ(unsaved.pictures, 0);
        EXPECT_TRUE(unsaved.defaultSettings);

        const ArtGenProvider free;
        EXPECT_FALSE(ArtGenUnitPriceOf({}, 0, &free).has_value());
        EXPECT_FALSE(ArtGenUnitPriceOf({}, 0, nullptr).has_value());
    }

    TEST(ArtGenPriceTest, APresetsContentSaysItsExtraFilesAndItsPictures) {
        const ArtGenPriceFacts facts = ArtGenPriceFactsOf(JsonDoc(R"({"regenerate":{"extra":3},"reference":{"mode":"style","image":"a.png","moreImages":["b.png"]}})"));
        EXPECT_EQ(facts.regenerateExtra, 3);
        EXPECT_EQ(facts.referencePictures, 2);
        const ArtGenPriceFacts none = ArtGenPriceFactsOf(JsonDoc(R"({"regenerate":{"extra":17},"reference":5})"));
        EXPECT_EQ(none.regenerateExtra, 0) << "the service refuses so many";
        EXPECT_EQ(none.referencePictures, 0);
    }

    TEST(ArtGenPriceTest, TheSpendSaysTodayAndTheLimitsOrWhyItIsUnknown) {
        char text[kArtGenPriceTextSize];
        FormatArtGenSpend(ArtGenSpend{0.25, 0.5, 2.0, {}}, text, sizeof(text));
        EXPECT_STREQ(text, "Spent today $0.2500 of $2.0000; one run may spend $0.5000");
        ArtGenSpend unknown;
        unknown.error = "the spend ledger is damaged";
        FormatArtGenSpend(unknown, text, sizeof(text));
        EXPECT_STREQ(text, "Spend unknown: the spend ledger is damaged");
        EXPECT_EQ(OverText(QuoteOf(100.0, 1, 16), unknown), "") << "no limit is known, so none is said to be passed";
    }

    TEST(ArtGenPriceTest, AWarningNamesTheLimitTheBaseFilesDoNotFit) {
        const ArtGenSpend spend{0.8, 0.5, 1.0, {}};
        EXPECT_EQ(OverText(QuoteOf(0.05, 1, 4, 16), spend), "") << "exactly what is left of the day, and the extra files do not count";
        const String day = OverText(QuoteOf(0.05, 1, 5), spend);
        EXPECT_NE(day.find("$0.2500, do not fit the $0.2000 left today"), String::npos) << day.c_str();
        EXPECT_EQ(day.find("limit of a run"), String::npos) << day.c_str();

        const ArtGenSpend fresh{0.0, 0.5, 2.0, {}};
        EXPECT_EQ(OverText(QuoteOf(0.05, 1, 10), fresh), "") << "exactly the limit of a run";
        const String run = OverText(QuoteOf(0.06, 1, 10), fresh);
        EXPECT_NE(run.find("$0.6000, do not fit the limit of a run ($0.5000)"), String::npos) << run.c_str();
        EXPECT_EQ(run.find("left today"), String::npos) << run.c_str();

        EXPECT_EQ(OverText(QuoteOf(0.05, 4, 10), fresh), "") << "each run has the limit of a run of its own";
        const String set = OverText(QuoteOf(0.05, 5, 10), fresh);
        EXPECT_NE(set.find("50 file(s) asked, up to $2.5000"), String::npos) << set.c_str();
        const String spent = OverText(QuoteOf(0.05, 1, 1), ArtGenSpend{3.0, 0.5, 2.0, {}});
        EXPECT_NE(spent.find("$0.0000 left today"), String::npos) << spent.c_str();
    }

    TEST(ArtGenPriceTest, TheBlockHoldsEveryLineAndASmallBufferIsCut) {
        const ArtGenSpend spend{0.0, 0.1, 2.0, {}};
        char text[kArtGenPriceTextSize];
        FormatArtGenPriceBlock(QuoteOf(0.05, 1, 4), &spend, text, sizeof(text));
        const String block(text);
        EXPECT_EQ(block.find("Up to $0.2000"), 0u);
        EXPECT_NE(block.find("\nSpent today"), String::npos);
        EXPECT_NE(block.find("\nThe 4 file(s) of a run"), String::npos) << block.c_str();
        FormatArtGenPriceBlock(QuoteOf(0.05, 1, 4), nullptr, text, sizeof(text));
        EXPECT_STREQ(text, "Up to $0.2000: 4 file(s) at up to $0.0500 each");
        char tiny[8];
        FormatArtGenPriceBlock(QuoteOf(0.05, 1, 4), &spend, tiny, sizeof(tiny));
        EXPECT_STREQ(tiny, "Up to $");
    }

    TEST(ArtGenProviderTest, TheStatesOfACloudProviderHaveWords) {
        EXPECT_EQ(ArtGenStateWords("no_key"), "no API key");
        EXPECT_EQ(ArtGenStateWords("quota"), "quota used up");
        EXPECT_EQ(ArtGenStateWords("billing"), "billing problem");
        EXPECT_EQ(ArtGenStateWords("offline"), "offline");
        EXPECT_EQ(ArtGenStateWords("asleep"), "asleep");
    }

}  // namespace BECore::Tests
