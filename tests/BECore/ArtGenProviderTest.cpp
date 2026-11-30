#include <Common/JsonDoc.h>
#include <Common/Printers.h>
#include <Common/Require.h>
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

}  // namespace BECore::Tests
