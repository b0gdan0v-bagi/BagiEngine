#include "ScenarioPicture.h"

#include <BECore/Control/JsonViewOps.h>
#include <BECore/File/File.h>
#include <cmath>

namespace BECore {

    namespace {

        constexpr uint32_t kMaxReferenceSide = 16384;
        constexpr size_t kMaxReferenceBytes = size_t{64} * 1024 * 1024;
        constexpr size_t kChannels = 4;
        constexpr uint8_t kOpaque = 255;
        // The difference map of tools/shots: the reference as grey at half its brightness, the changed pixels red
        constexpr double kLumaRed = 0.299;
        constexpr double kLumaGreen = 0.587;
        constexpr double kLumaBlue = 0.114;
        constexpr double kMapDim = 0.5;

        struct Box {
            uint32_t x0 = 0;
            uint32_t y0 = 0;
            uint32_t x1 = 0;
            uint32_t y1 = 0;
        };

        struct Difference {
            uint64_t changed = 0;
            uint64_t compared = 0;
            Box box;  // of the changed pixels
        };

        bool IsChanged(const PixelBuffer& a, const PixelBuffer& b, size_t offset, int64_t threshold) {
            for (size_t channel = 0; channel < kChannels; ++channel) {
                if (std::abs(static_cast<int>(a.rgba[offset + channel]) - static_cast<int>(b.rgba[offset + channel])) > threshold) {
                    return true;
                }
            }
            return false;
        }

        /// @p a and @p b have one size; @p map, when given, is filled with the difference map
        Difference Compare(const PixelBuffer& a, const PixelBuffer& b, const Box& region, int64_t threshold, PixelBuffer* map) {
            Difference difference;
            difference.compared = static_cast<uint64_t>(region.x1 - region.x0 + 1) * (region.y1 - region.y0 + 1);
            difference.box = {a.width, a.height, 0, 0};
            if (map != nullptr) {
                *map = {a.width, a.height, Vector<uint8_t>(a.rgba.size(), kOpaque)};
            }
            for (uint32_t y = 0; y < a.height; ++y) {
                for (uint32_t x = 0; x < a.width; ++x) {
                    const size_t offset = (static_cast<size_t>(y) * a.width + x) * kChannels;
                    const bool changed = x >= region.x0 && x <= region.x1 && y >= region.y0 && y <= region.y1 && IsChanged(a, b, offset, threshold);
                    if (changed) {
                        ++difference.changed;
                        difference.box = {std::min(difference.box.x0, x), std::min(difference.box.y0, y), std::max(difference.box.x1, x), std::max(difference.box.y1, y)};
                    }
                    if (map != nullptr) {
                        const auto grey = static_cast<uint8_t>((kLumaRed * a.rgba[offset] + kLumaGreen * a.rgba[offset + 1] + kLumaBlue * a.rgba[offset + 2]) * kMapDim);
                        map->rgba[offset] = changed ? kOpaque : grey;
                        map->rgba[offset + 1] = changed ? 0 : grey;
                        map->rgba[offset + 2] = changed ? 0 : grey;
                    }
                }
            }
            return difference;
        }

        std::expected<PixelBuffer, String> ReadPicture(const ScenarioPictureCodec& codec, StringView path) {
            const std::expected<Vector<uint8_t>, String> bytes = ReadFileBytes(path, kMaxReferenceBytes);
            if (!bytes) {
                return std::unexpected(bytes.error());
            }
            return codec.decode({bytes->data(), bytes->size()}, kMaxReferenceSide);
        }

        ScenarioReferenceResult Fail(String expected, String actual) {
            return {{false, std::move(expected), std::move(actual)}, false};
        }

        ScenarioReferenceResult Update(const ScenarioPictureCodec& codec, const ScenarioReferenceFiles& files, const PixelBuffer& picture, Span<const uint8_t> actual) {
            if (!files.reference.empty()) {
                const std::expected<PixelBuffer, String> old = ReadPicture(codec, files.reference);
                if (old && old->width == picture.width && old->height == picture.height && old->rgba == picture.rgba) {
                    return {};
                }
            }
            if (const std::expected<void, String> written = WriteFileAtomically(files.updatedPath, actual); !written) {
                return Fail("a writable reference {}"_format(files.updatedPath), written.error());
            }
            return {{}, true};
        }

    }  // namespace

    ScenarioReference ReadScenarioReference(JsonView reference) {
        ScenarioReference spec;
        if (const Optional<JsonView> png = reference.Find("png")) {
            png->ReadText(spec.png);
        }
        if (const Optional<JsonView> threshold = reference.Find("threshold")) {
            spec.threshold = threshold->AsInt64().value_or(0);
        }
        if (const Optional<JsonView> maxShare = reference.Find("maxShare")) {
            spec.maxShare = maxShare->AsDouble().value_or(0.0);
        }
        if (const Optional<JsonView> region = reference.Find("region")) {
            Array<int64_t, 4> corners{};
            size_t i = 0;
            for (const JsonView corner : region->Items()) {
                if (i < corners.size()) {
                    corners[i++] = corner.AsInt64().value_or(0);
                }
            }
            spec.region = corners;
        }
        return spec;
    }

    ScenarioReferenceResult CheckScenarioReference(const ScenarioPictureCodec& codec, const ScenarioReference& spec, const ScenarioReferenceFiles& files, Span<const uint8_t> actual, bool update) {
        const String wanted = "{}: at most {}% of the pixels changed by more than {}"_format(spec.png, spec.maxShare * 100.0, spec.threshold);
        if (codec.decode == nullptr || codec.encodePng == nullptr) {
            return Fail(wanted, "this program reads no pictures");
        }
        const std::expected<PixelBuffer, String> picture = codec.decode(actual, kMaxReferenceSide);
        if (!picture) {
            return Fail(wanted, "no usable picture: {}"_format(picture.error()));
        }
        if (update) {
            return Update(codec, files, *picture, actual);
        }
        if (files.reference.empty()) {
            return Fail(wanted, "there is no reference picture; scenario_run with \"update\": true makes it from a run");
        }
        const std::expected<PixelBuffer, String> reference = ReadPicture(codec, files.reference);
        if (!reference) {
            return Fail(wanted, "the reference {} cannot be read: {}"_format(files.reference, reference.error()));
        }
        if (reference->width != picture->width || reference->height != picture->height) {
            return Fail(wanted, "size {}x{}, the reference is {}x{}; actual picture: {}"_format(picture->width, picture->height, reference->width, reference->height, files.actualPath));
        }
        Box region{0, 0, reference->width - 1, reference->height - 1};
        if (spec.region) {
            const auto [x0, y0, x1, y1] = *spec.region;
            if (x0 < 0 || y0 < 0 || x0 > x1 || y0 > y1 || x1 >= reference->width || y1 >= reference->height) {
                return Fail(wanted, "the line cannot be compared: the region [{},{},{},{}] is not inside the picture {}x{}"_format(x0, y0, x1, y1, reference->width, reference->height));
            }
            region = {static_cast<uint32_t>(x0), static_cast<uint32_t>(y0), static_cast<uint32_t>(x1), static_cast<uint32_t>(y1)};
        }
        const Difference difference = Compare(*reference, *picture, region, spec.threshold, nullptr);
        const double share = static_cast<double>(difference.changed) / static_cast<double>(difference.compared);
        if (share <= spec.maxShare) {
            return {};
        }
        PixelBuffer map;
        Compare(*reference, *picture, region, spec.threshold, &map);
        String saved = "actual picture: {}"_format(files.actualPath);
        const std::expected<Vector<uint8_t>, String> png = codec.encodePng(map);
        if (png && WriteFileAtomically(files.diffPath, Span<const uint8_t>(png->data(), png->size()), WriteDurability::Flushed)) {
            saved += "; difference map: {}"_format(files.diffPath);
        }
        return Fail(wanted, "{}% changed ({} of {} px), box [{},{},{},{}]; {}"_format(share * 100.0, difference.changed, difference.compared, difference.box.x0, difference.box.y0, difference.box.x1,
                                                                                      difference.box.y1, saved));
    }

}  // namespace BECore
