#include "ArtGenAnswers.h"

#include <BECore/Control/JsonWriter.h>
#include <Generated/ArtGenAnswers.gen.hpp>

namespace BECore {

    ArtGenReferenceAnswer MakeArtGenReferenceAnswer(const ArtGenReference& reference) {
        ArtGenReferenceAnswer answer;
        answer.image = reference.image;
        answer.mode = reference.mode;
        if (!reference.moreImages.empty()) {
            answer.moreImages = reference.moreImages;
        }
        answer.weight = reference.weight;
        return answer;
    }

    void ArtGenSizesAnswer::WriteJson(JsonWriter& writer) const {
        writer.BeginArray();
        for (const ArtGenPictureSize& size : sizes) {
            writer.BeginArray();
            writer.Value(size.width);
            writer.Value(size.height);
            writer.EndArray();
        }
        writer.EndArray();
    }

    ArtGenProviderAnswer MakeArtGenProviderAnswer(const ArtGenProvider& provider) {
        ArtGenProviderAnswer answer;
        answer.name = provider.name;
        answer.title = provider.title;
        answer.state = provider.state;
        answer.reason = provider.reason;
        if (!provider.model.empty()) {
            answer.model = provider.model;
        }
        const ArtGenCapabilities& capabilities = provider.capabilities;
        answer.capabilities.alphaOutput = capabilities.alphaOutput;
        answer.capabilities.kinds = capabilities.kinds;
        answer.capabilities.localSetup = capabilities.localSetup;
        answer.capabilities.maxReferences = capabilities.maxReferences;
        answer.capabilities.negative = capabilities.negative;
        answer.capabilities.referenceModes = capabilities.referenceModes;
        answer.capabilities.referenceWeight = capabilities.referenceWeight;
        answer.capabilities.seedReproduces = capabilities.seedReproduces;
        if (!capabilities.sizes.empty()) {
            answer.capabilities.sizes.emplace().sizes = capabilities.sizes;
        }
        if (provider.pricePerImage) {
            answer.price.emplace().perImage = *provider.pricePerImage;
        }
        if (provider.spend) {
            ArtGenSpendAnswer& spend = answer.spend.emplace();
            if (!provider.spend->error.empty()) {
                spend.error = provider.spend->error;
            } else {
                spend.perDay = provider.spend->perDay;
                spend.perRun = provider.spend->perRun;
                spend.today = provider.spend->today;
            }
        }
        return answer;
    }

}  // namespace BECore
