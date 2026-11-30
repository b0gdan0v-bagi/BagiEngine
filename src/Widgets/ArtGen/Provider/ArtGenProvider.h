#pragma once

#include <BECore/Control/JsonView.h>
#include <BECore/Types/Types.h>
#include <Widgets/ArtGen/ArtGenInputValue.h>
#include <cstdint>

namespace BECore {

    /// The provider of a preset that names none
    inline constexpr StringView kArtGenDefaultProvider = "comfyui";

    /// A picture size a provider makes, in pixels
    struct ArtGenPictureSize {
        int32_t width = 0;
        int32_t height = 0;
    };

    /// What a provider can do, the `capabilities` of the service's poll (tools/artgen/artgen_generators.py `Capabilities`). The defaults
    /// are of one that can do nothing
    struct ArtGenCapabilities {
        Vector<String> kinds;
        Vector<String> referenceModes;
        Vector<ArtGenPictureSize> sizes;  // empty: any size
        int32_t maxReferences = 0;        // the most pictures of one job
        bool alphaOutput = false;
        bool localSetup = false;  // installed, started and stopped on the service's machine
        bool negative = false;
        bool referenceWeight = false;
        bool seedReproduces = false;
    };

    /// What a paid provider spent today and may spend, USD. With an `error` the service cannot tell and the amounts mean nothing
    struct ArtGenSpend {
        double today = 0.0;
        double perRun = 0.0;
        double perDay = 0.0;
        String error;
    };

    /// A provider as the service described it in a poll (CLAUDE.md here)
    struct ArtGenProvider {
        String name;
        String title;
        String state;  // "ready", else why not, as the service says it
        String reason;
        String model;                // empty: it names none
        bool usesWorkflows = false;  // a preset of it names a workflow, and the form comes from that
        ArtGenCapabilities capabilities;
        Vector<ArtGenWorkflowInput> inputs;  // the form of a provider without workflows
        Optional<double> pricePerImage;      // USD, at the default settings; none: free
        Optional<ArtGenSpend> spend;
    };

    /// The `providers` list of a poll, in its order. A row that is no object or has no name is left out, and so is a later row of a name;
    /// a member of a wrong type reads as absent
    [[nodiscard]] Vector<ArtGenProvider> ReadArtGenProviders(JsonView list);

    /// An amount of money, USD: a finite number member, 0 or more
    [[nodiscard]] Optional<double> ArtGenAmountOf(JsonView object, StringView key);

    /// The provider a preset's content names: its `provider` text, else (absent, empty, no text) the default one
    [[nodiscard]] String ArtGenProviderOfContent(JsonView preset);

}  // namespace BECore
