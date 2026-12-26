#include "ArtGenProvider.h"

#include <BECore/Control/ControlParams.h>
#include <BECore/Control/JsonViewOps.h>
#include <EASTL/algorithm.h>

namespace BECore {

    namespace {

        constexpr size_t kSidesOfSize = 2;

        struct StateWords {
            StringView state;
            StringView words;
        };

        constexpr Array<StateWords, 8> kStateWords = {{
            {"no_key", "no API key"},
            {"quota", "quota used up"},
            {"billing", "billing problem"},
            {"offline", "offline"},
            {"not_installed", "not installed"},
            {"not_running", "not running"},
            {"signed_out", "not signed in"},
            {"no_orders", "takes no orders yet"},
        }};

        String TextOf(JsonView object, StringView key) {
            return GetParamString(object, key).value_or(String());
        }

        bool FlagOf(JsonView object, StringView key) {
            return GetParamBool(object, key).value_or(false);
        }

        /// The strings of a list member; what is no string is left out
        Vector<String> TextsOf(JsonView object, StringView key) {
            Vector<String> texts;
            if (const Optional<JsonView> list = FindParam(object, key); list && list->IsArray()) {
                for (const JsonView item : list->Items()) {
                    String text;
                    if (item.ReadText(text)) {
                        texts.push_back(std::move(text));
                    }
                }
            }
            return texts;
        }

        /// A side of a picture: a positive integer that fits
        Optional<int32_t> SideOf(JsonView value) {
            const Optional<int64_t> side = value.AsInt64();
            if (!side || *side <= 0 || *side > std::numeric_limits<int32_t>::max()) {
                return {};
            }
            return static_cast<int32_t>(*side);
        }

        /// `[width, height]` pairs; what is no pair of sides is left out
        Vector<ArtGenPictureSize> SizesOf(JsonView object) {
            Vector<ArtGenPictureSize> sizes;
            const Optional<JsonView> list = FindParam(object, "sizes");
            if (!list || !list->IsArray()) {
                return sizes;
            }
            for (const JsonView item : list->Items()) {
                if (!item.IsArray() || item.Size() != kSidesOfSize) {
                    continue;
                }
                Vector<int32_t> sides;
                for (const JsonView value : item.Items()) {
                    if (const Optional<int32_t> side = SideOf(value)) {
                        sides.push_back(*side);
                    }
                }
                if (sides.size() == kSidesOfSize) {
                    sizes.push_back({sides[0], sides[1]});
                }
            }
            return sizes;
        }

        ArtGenCapabilities ReadCapabilities(JsonView object) {
            ArtGenCapabilities read;
            read.kinds = TextsOf(object, "kinds");
            read.referenceModes = TextsOf(object, "referenceModes");
            read.sizes = SizesOf(object);
            const int64_t most = GetParamInt(object, "maxReferences").value_or(0);
            read.maxReferences = static_cast<int32_t>(eastl::clamp<int64_t>(most, 0, std::numeric_limits<int32_t>::max()));
            read.alphaOutput = FlagOf(object, "alphaOutput");
            read.localSetup = FlagOf(object, "localSetup");
            read.negative = FlagOf(object, "negative");
            read.referenceWeight = FlagOf(object, "referenceWeight");
            read.seedReproduces = FlagOf(object, "seedReproduces");
            return read;
        }

        /// `{error}`, or all three amounts: a spend that misses one is none, so no zero is shown for what was not said
        Optional<ArtGenSpend> ReadSpend(JsonView object) {
            if (String error = TextOf(object, "error"); !error.empty()) {
                ArtGenSpend failed;
                failed.error = std::move(error);
                return failed;
            }
            const Optional<double> today = ArtGenAmountOf(object, "today");
            const Optional<double> perRun = ArtGenAmountOf(object, "perRun");
            const Optional<double> perDay = ArtGenAmountOf(object, "perDay");
            if (!today || !perRun || !perDay) {
                return {};
            }
            return ArtGenSpend{*today, *perRun, *perDay, String()};
        }

    }  // namespace

    StringView ArtGenStateWords(StringView state) {
        for (const StateWords& known : kStateWords) {
            if (known.state == state) {
                return known.words;
            }
        }
        return state;
    }

    Vector<ArtGenProvider> ReadArtGenProviders(JsonView list) {
        Vector<ArtGenProvider> providers;
        if (!list.IsArray()) {
            return providers;
        }
        for (const JsonView row : list.Items()) {
            ArtGenProvider provider;
            provider.name = TextOf(row, "name");
            const auto sameName = [&provider](const ArtGenProvider& known) { return known.name == provider.name; };
            if (provider.name.empty() || eastl::any_of(providers.begin(), providers.end(), sameName)) {
                continue;
            }
            provider.title = GetParamString(row, "title").value_or(provider.name);
            provider.state = TextOf(row, "state");
            provider.reason = TextOf(row, "reason");
            provider.model = TextOf(row, "model");
            // A service that does not say it: only the default provider has workflows
            provider.usesWorkflows = GetParamBool(row, "workflows").value_or(StringView(provider.name) == kArtGenDefaultProvider);
            if (const Optional<JsonView> capabilities = FindParam(row, "capabilities")) {
                provider.capabilities = ReadCapabilities(*capabilities);
            }
            if (const Optional<JsonView> inputs = FindParam(row, "inputs")) {
                provider.inputs = ReadArtGenWorkflowInputs(*inputs);
            }
            if (const Optional<JsonView> price = FindParam(row, "price")) {
                provider.pricePerImage = ArtGenAmountOf(*price, "perImage");
            }
            if (const Optional<JsonView> spend = FindParam(row, "spend")) {
                provider.spend = ReadSpend(*spend);
            }
            providers.push_back(std::move(provider));
        }
        return providers;
    }

    Optional<double> ArtGenAmountOf(JsonView object, StringView key) {
        const Optional<double> amount = GetParamNumber(object, key);
        return amount && *amount >= 0.0 ? amount : Optional<double>();
    }

    String ArtGenProviderOfContent(JsonView preset) {
        String name = TextOf(preset, "provider");
        return name.empty() ? String(kArtGenDefaultProvider) : name;
    }

    bool ArtGenUsesWorkflows(StringView name, const ArtGenProvider* described) {
        return described != nullptr ? described->usesWorkflows : name == kArtGenDefaultProvider;
    }

    bool ArtGenTakesNegative(const ArtGenProvider* described) {
        return described == nullptr || described->capabilities.negative;
    }

    bool ArtGenTakesReferenceWeight(const ArtGenProvider* described) {
        return described == nullptr || described->capabilities.referenceWeight;
    }

    bool ArtGenTakesReferenceMode(const ArtGenProvider* described, StringView mode) {
        if (described == nullptr) {
            return true;
        }
        const Vector<String>& modes = described->capabilities.referenceModes;
        return eastl::any_of(modes.begin(), modes.end(), [mode](const String& taken) { return StringView(taken) == mode; });
    }

    ArtGenReference ArtGenReferenceTakenBy(ArtGenReference reference, const ArtGenCapabilities& capabilities) {
        const size_t held = static_cast<size_t>(eastl::max(capabilities.maxReferences - 1, 0));
        if (reference.moreImages.size() > held) {
            reference.moreImages.resize(held);
        }
        if (!capabilities.referenceWeight) {
            reference.weight.reset();
        }
        return reference;
    }

}  // namespace BECore
