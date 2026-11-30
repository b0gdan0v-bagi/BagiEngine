#include "ArtGenPrice.h"

#include <BECore/Control/ControlParams.h>
#include <EASTL/algorithm.h>
#include <cmath>

namespace BECore {

    namespace {

        constexpr double kMicrosPerUsd = 1e6;
        /// The service drops the noise of binary floats at this part of a millionth before it rounds, so 0.1 USD is not a millionth more
        constexpr double kNoisePerMicro = 1e3;
        /// The most an amount may be (`MAX_USD` of the service); it also keeps the sums of a quote in range
        constexpr double kMostUsd = 1e9;

        double ScaledMicros(double usd) {
            return std::round(eastl::min(usd, kMostUsd) * kMicrosPerUsd * kNoisePerMicro) / kNoisePerMicro;
        }

        int64_t MicrosUp(double usd) {
            return static_cast<int64_t>(std::ceil(ScaledMicros(usd)));
        }

        int64_t MicrosDown(double usd) {
            return static_cast<int64_t>(std::floor(ScaledMicros(usd)));
        }

        double Usd(int64_t micros) {
            return static_cast<double>(micros) / kMicrosPerUsd;
        }

        /// Text added to a fixed buffer, cut at its end and always terminated
        class Lines {
        public:
            Lines(char* out, size_t size) : _out(out), _size(size) {
                if (_size > 0) {
                    _out[0] = '\0';
                }
            }

            template <typename... TArgs>
            void Add(FormatString<TArgs...> format, TArgs&&... args) {
                if (_length + 1 >= _size) {
                    return;
                }
                const FormatResult written = FormatToN(_out + _length, _size - 1 - _length, format, std::forward<TArgs>(args)...);
                _length = eastl::min(_length + written.size, _size - 1);
                _out[_length] = '\0';
            }

            [[nodiscard]] bool IsEmpty() const {
                return _length == 0;
            }

        private:
            char* _out;
            size_t _size;
            size_t _length = 0;
        };

        void AddQuote(Lines& lines, const ArtGenQuote& quote) {
            const int64_t file = MicrosUp(quote.unit.perFile);
            const int64_t asked = static_cast<int64_t>(quote.runs) * quote.files;
            lines.Add("Up to ${:.4f}: ", Usd(asked * file));
            if (quote.runs > 1) {
                lines.Add("{} runs of ", quote.runs);
            }
            lines.Add("{} file(s) at up to ${:.4f} each", quote.files, Usd(file));
            if (quote.extra > 0) {
                const int64_t most = static_cast<int64_t>(quote.runs) * (quote.files + quote.extra);
                lines.Add(", and up to {} extra{}: ${:.4f} in all", quote.extra, quote.runs > 1 ? " per run" : "", Usd(most * file));
            }
            if (quote.unit.defaultSettings) {
                lines.Add("\nThe price is the provider's for its default settings, not this preset's own");
            }
            if (quote.pictures > quote.unit.pictures) {
                lines.Add("\nNot every reference picture sent is in this price: it may be higher");
            }
        }

        void AddSpend(Lines& lines, const ArtGenSpend& spend) {
            if (!spend.error.empty()) {
                lines.Add("Spend unknown: {}", spend.error);
                return;
            }
            lines.Add("Spent today ${:.4f} of ${:.4f}; one run may spend ${:.4f}", spend.today, spend.perDay, spend.perRun);
        }

        void AddOverLimit(Lines& lines, const ArtGenQuote& quote, const ArtGenSpend& spend, StringView before) {
            if (!spend.error.empty()) {
                return;
            }
            const int64_t file = MicrosUp(quote.unit.perFile);
            const int64_t run = quote.files * file;
            const int64_t runLimit = MicrosDown(spend.perRun);
            if (run > runLimit) {
                lines.Add("{}The {} file(s) of a run, up to ${:.4f}, do not fit the limit of a run (${:.4f}): the service refuses", before, quote.files, Usd(run), Usd(runLimit));
                before = "\n";
            }
            const int64_t files = static_cast<int64_t>(quote.runs) * quote.files;
            const int64_t asked = files * file;
            const int64_t today = std::llround(ScaledMicros(spend.today));
            const int64_t dayLimit = MicrosDown(spend.perDay);
            if (today + asked > dayLimit) {
                const int64_t left = eastl::max<int64_t>(dayLimit - today, 0);
                lines.Add("{}The {} file(s) asked, up to ${:.4f}, do not fit the ${:.4f} left today: the service refuses what does not fit", before, files, Usd(asked), Usd(left));
            }
        }

    }  // namespace

    ArtGenPriceFacts ArtGenPriceFactsOf(JsonView preset) {
        ArtGenPriceFacts facts;
        if (const Optional<JsonView> regenerate = FindParam(preset, "regenerate")) {
            const int64_t extra = GetParamInt(*regenerate, "extra").value_or(0);
            facts.regenerateExtra = extra > 0 && extra <= kArtGenMaxRegenerateExtra ? static_cast<int32_t>(extra) : 0;
        }
        if (const Optional<JsonView> own = FindParam(preset, "reference")) {
            if (const auto reference = ReadArtGenReference(*own)) {
                facts.referencePictures = ArtGenPicturesOf(*reference);
            }
        }
        return facts;
    }

    int32_t ArtGenPicturesOf(const ArtGenReference& reference) {
        return 1 + static_cast<int32_t>(reference.moreImages.size());
    }

    Optional<ArtGenUnitPrice> ArtGenUnitPriceOf(Optional<double> saved, int32_t savedPictures, const ArtGenProvider* provider) {
        if (saved) {
            return ArtGenUnitPrice{*saved, savedPictures, false};
        }
        if (provider != nullptr && provider->pricePerImage) {
            return ArtGenUnitPrice{*provider->pricePerImage, 0, true};
        }
        return {};
    }

    void FormatArtGenQuote(const ArtGenQuote& quote, char* out, size_t size) {
        Lines lines(out, size);
        AddQuote(lines, quote);
    }

    void FormatArtGenSpend(const ArtGenSpend& spend, char* out, size_t size) {
        Lines lines(out, size);
        AddSpend(lines, spend);
    }

    bool FormatArtGenOverLimit(const ArtGenQuote& quote, const ArtGenSpend& spend, char* out, size_t size) {
        Lines lines(out, size);
        AddOverLimit(lines, quote, spend, "");
        return !lines.IsEmpty();
    }

    void FormatArtGenPriceBlock(const ArtGenQuote& quote, const ArtGenSpend* spend, char* out, size_t size) {
        Lines lines(out, size);
        AddQuote(lines, quote);
        if (spend != nullptr) {
            lines.Add("\n");
            AddSpend(lines, *spend);
            AddOverLimit(lines, quote, *spend, "\n");
        }
    }

}  // namespace BECore
