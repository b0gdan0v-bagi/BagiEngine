#include "ScenarioPicture.h"

#include <BECore/Control/JsonViewOps.h>
#include <BECore/File/File.h>
#include <BECore/File/Path.h>
#include <BECore/Logger/LogEvent.h>
#include <BECore/Renderer/Shader/ShaderCache.h>
#include <EASTL/sort.h>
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

        StringView ActualName(const ScenarioReferenceFiles& files) {
            return files.actualPath.empty() ? StringView("not kept") : StringView(files.actualPath);
        }

        bool WriteMap(const ScenarioReferenceFiles& files, Span<const uint8_t> png) {
            return files.store != nullptr ? files.store->Write(files.diffPath, png) : WriteFileAtomically(files.diffPath, png, WriteDurability::Flushed).has_value();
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

        struct RunFolderAge {
            int64_t modifyTimeNs = 0;
            String path;
        };

        /// Removes the oldest run folders of @p base, so that with one more there are kKeptScenarioPictureRuns
        void PruneRunFolders(StringView base) {
            if (IsSymbolicLink(base)) {
                return;
            }
            Vector<RunFolderAge> runs;
            static_cast<void>(WalkDirectory(base, WalkMode::Folder, [&runs, base](StringView name, FileKind kind) {
                if (kind == FileKind::Directory) {
                    String path = "{}/{}"_format(base, name);
                    // A link shows the kind of its target, which is not the runner's to remove
                    if (const Optional<FileInfo> info = GetFileInfo(path); info && !IsSymbolicLink(path)) {
                        runs.push_back({info->modifyTimeNs, std::move(path)});
                    }
                }
                return true;
            }));
            eastl::sort(runs.begin(), runs.end(), [](const RunFolderAge& a, const RunFolderAge& b) { return a.modifyTimeNs > b.modifyTimeNs; });
            for (size_t i = kKeptScenarioPictureRuns - 1; i < runs.size(); ++i) {
                static_cast<void>(RemoveTree(runs[i].path));
            }
        }

    }  // namespace

    void ScenarioPictureStore::Reset() {
        _folder.clear();
        _bytesLeft = _byteCap;
        _warned = false;
    }

    const String& ScenarioPictureStore::RunFolder(StringView base) {
        if (_folder.empty() && !base.empty()) {
            PruneRunFolders(base);
            _folder = "{}/{}"_format(base, ShaderCache::UniqueName());
        }
        return _folder;
    }

    bool ScenarioPictureStore::Write(const String& path, Span<const uint8_t> bytes) {
        const Optional<FileInfo> old = GetFileInfo(path);
        const uint64_t room = _bytesLeft + (old ? old->size : 0);
        if (bytes.size() > room) {
            if (!_warned) {
                _warned = true;
                LOG_WARNING("[Scenario] The pictures of this run are at their limit of {} bytes: what follows is compared and not written", _byteCap);
            }
            return false;
        }
        if (!WriteFileAtomically(path, bytes, WriteDurability::Flushed)) {
            return false;
        }
        _bytesLeft = room - bytes.size();
        return true;
    }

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
            return Fail(wanted, "size {}x{}, the reference is {}x{}; actual picture: {}"_format(picture->width, picture->height, reference->width, reference->height, ActualName(files)));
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
        String saved = "actual picture: {}"_format(ActualName(files));
        const std::expected<Vector<uint8_t>, String> png = codec.encodePng(map);
        if (png && WriteMap(files, {png->data(), png->size()})) {
            saved += "; difference map: {}"_format(files.diffPath);
        }
        return Fail(wanted, "{}% changed ({} of {} px), box [{},{},{},{}]; {}"_format(share * 100.0, difference.changed, difference.compared, difference.box.x0, difference.box.y0, difference.box.x1,
                                                                                      difference.box.y1, saved));
    }

}  // namespace BECore
