#include "ArtGenGpuFiles.h"

#include <BECore/Control/ControlParams.h>
#include <BECore/Control/JsonTape.h>
#include <BECore/Control/JsonView.h>
#include <BECore/Control/JsonViewOps.h>
#include <BECore/Control/JsonWriter.h>
#include <BECore/File/File.h>
#include <BECore/Utils/AsciiText.h>
#include <BECore/Utils/Sha256.h>
#include <Widgets/ArtGen/Sets/ArtGenSet.h>

namespace BECore {

    namespace {

        constexpr int kRecordIndent = 2;
        constexpr size_t kReadChunkBytes = 64 * 1024;

        /// The `.artgen.json` as the service writes one
        String RecordText(StringView provenance) {
            JsonTape tape;
            static_cast<void>(tape.Parse(provenance));
            String text;
            JsonWriter writer(text, kRecordIndent);
            WriteJsonSorted(writer, JsonView(tape, 0));
            text += '\n';
            return text;
        }

    }  // namespace

    Optional<StringView> ArtGenGpuKindOfFile(StringView name) {
        if (AsciiText::EndsWithIgnoreCase(name, kArtGenGpuRawModelSuffix)) {
            return std::nullopt;
        }
        for (const StringView suffix : kArtGenGpuVariantSuffixes) {
            if (AsciiText::EndsWithIgnoreCase(name, suffix)) {
                if (suffix == ".glb") {
                    return kKindModel;
                }
                return suffix == ".flac" ? kKindAudio : kKindImage;
            }
        }
        return std::nullopt;
    }

    Optional<int64_t> ArtGenGpuSeedOf(StringView provenance) {
        JsonTape tape;
        if (provenance.empty() || !tape.Parse(provenance)) {
            return std::nullopt;
        }
        const Optional<int64_t> seed = GetParamInt(JsonView(tape, 0), "seed");
        return seed && *seed >= 0 ? seed : std::nullopt;
    }

    Vector<ArtGenGpuFile> SelectArtGenGpuFiles(ArtGenGpuOrder& order, FunctionRef<void(const ArtGenGpuFile&, StringView)> onSkipped) {
        if (order.refusedFiles > 0) {
            LOG_WARNING("ArtGen GPU: {} files of an order are not taken (an unusable or repeated row, or past the cap)", order.refusedFiles);
        }
        const bool models = std::any_of(order.files.begin(), order.files.end(), [](const ArtGenGpuFile& file) { return ArtGenGpuKindOfFile(file.name) == kKindModel; });
        Vector<ArtGenGpuFile> files;
        for (ArtGenGpuFile& file : order.files) {
            const Optional<StringView> kind = ArtGenGpuKindOfFile(file.name);
            if (AsciiText::EndsWithIgnoreCase(file.name, kArtGenGpuRawModelSuffix) || (models && kind != kKindModel)) {
                continue;
            }
            if (!kind) {
                onSkipped(file, "it is no picture, sound or model");
            } else if (!ArtGenGpuSeedOf(file.provenance)) {
                onSkipped(file, "it has no provenance with a seed");
            } else {
                files.push_back(std::move(file));
            }
        }
        return files;
    }

    bool ArtGenGpuFileHolds(const Path& path, uint64_t size, StringView sha256) {
        const Optional<FileInfo> info = GetFileInfo(path.View());
        if (!info || info->size != size) {
            return false;
        }
        auto file = File::Open(path.View(), FileMode::Read);
        if (!file) {
            return false;
        }
        Sha256Hasher hasher;
        Vector<uint8_t> chunk(kReadChunkBytes);
        while (true) {
            const auto read = file->Read(chunk.data(), chunk.size());
            if (!read) {
                return false;
            }
            if (*read == 0) {
                return Sha256Hex(hasher.Finish()) == sha256;
            }
            hasher.Update(Span<const uint8_t>(chunk.data(), *read));
        }
    }

    bool ArtGenGpuBytesMatch(const ArtGenGpuFile& file, Span<const uint8_t> bytes) {
        return bytes.size() == file.size && Sha256Hex(Sha256(bytes)) == file.sha256;
    }

    std::expected<void, String> WriteArtGenGpuBytes(const Path& folder, const ArtGenGpuFile& file, Span<const uint8_t> bytes) {
        return WriteFileAtomically((folder / file.name).View(), bytes);
    }

    std::expected<void, String> WriteArtGenGpuRecord(const Path& folder, const ArtGenGpuFile& file) {
        const Path record = folder / Format("{}{}", PathStem(file.name), kArtGenGpuRecordSuffix);
        return WriteFileAtomically(record.View(), StringView(RecordText(file.provenance)));
    }

}  // namespace BECore
