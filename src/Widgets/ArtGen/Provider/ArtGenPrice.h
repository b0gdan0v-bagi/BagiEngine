#pragma once

#include <BECore/Control/JsonView.h>
#include <BECore/Types/Types.h>
#include <Widgets/ArtGen/Provider/ArtGenProvider.h>
#include <cstdint>

namespace BECore {

    /// The most extra files a preset's `regenerate` may ask for (tools/artgen/artgen_preset.py)
    inline constexpr int32_t kArtGenMaxRegenerateExtra = 16;
    /// Room for every line of `FormatArtGenPriceBlock`
    inline constexpr size_t kArtGenPriceTextSize = 640;

    /// What a preset's content adds to the price of a request
    struct ArtGenPriceFacts {
        int32_t regenerateExtra = 0;    // the most files a run makes beyond those asked (`regenerate.extra`); 0 for a value the service refuses
        int32_t referencePictures = 0;  // of its own `reference`
    };

    [[nodiscard]] ArtGenPriceFacts ArtGenPriceFactsOf(JsonView preset);
    /// The pictures a request with @p reference sends
    [[nodiscard]] int32_t ArtGenPicturesOf(const ArtGenReference& reference);

    /// The most one file may cost, USD, as far as the polls tell, and what that figure counts
    struct ArtGenUnitPrice {
        double perFile = 0.0;
        int32_t pictures = 0;          // reference pictures
        bool defaultSettings = false;  // the provider's, for its default settings
    };

    /// @p saved, the price of a saved unchanged preset's row, counts that preset's own @p savedPictures. Without it the price is @p provider's,
    /// for its default settings and no picture. None: a free preset, or nobody said a price
    [[nodiscard]] Optional<ArtGenUnitPrice> ArtGenUnitPriceOf(Optional<double> saved, int32_t savedPictures, const ArtGenProvider* provider);

    /// What a click may cost at most: `runs` runs, each of `files` files and up to `extra` more, every file sent with `pictures` pictures
    struct ArtGenQuote {
        ArtGenUnitPrice unit;
        int32_t runs = 1;
        int32_t files = 0;
        int32_t extra = 0;
        int32_t pictures = 0;
    };

    // The lines of the panel, written into @p out so that a frame builds no string. Amounts are counted as the service counts them
    // (tools/artgen/artgen_spend.py): a price rounded up and a limit down to millionths of a USD

    /// The most the quote can cost, and what the figure leaves out
    void FormatArtGenQuote(const ArtGenQuote& quote, char* out, size_t size);
    /// What was spent today and the limits, or why that cannot be told
    void FormatArtGenSpend(const ArtGenSpend& spend, char* out, size_t size);
    /// Why the files asked (no extra one) do not fit what @p spend leaves; false and empty when they do, or the spend is not known
    bool FormatArtGenOverLimit(const ArtGenQuote& quote, const ArtGenSpend& spend, char* out, size_t size);
    /// The lines above together (@p spend null: the price alone), for a tooltip
    void FormatArtGenPriceBlock(const ArtGenQuote& quote, const ArtGenSpend* spend, char* out, size_t size);

}  // namespace BECore
