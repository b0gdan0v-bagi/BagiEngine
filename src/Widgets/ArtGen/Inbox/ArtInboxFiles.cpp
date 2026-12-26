#include "ArtInboxFiles.h"

#include <BECore/Control/ControlParams.h>
#include <BECore/Control/JsonTape.h>
#include <BECore/Control/JsonView.h>
#include <BECore/Control/JsonViewOps.h>
#include <BECore/Control/JsonWriter.h>
#include <BECore/File/File.h>
#include <BECore/Utils/AsciiText.h>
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

    Optional<StringView> ArtInboxKindOfFile(StringView name) {
        if (AsciiText::EndsWithIgnoreCase(name, kArtInboxRawModelSuffix)) {
            return std::nullopt;
        }
        for (const StringView suffix : kArtInboxVariantSuffixes) {
            if (AsciiText::EndsWithIgnoreCase(name, suffix)) {
                if (suffix == ".glb") {
                    return kKindModel;
                }
                return suffix == ".flac" ? kKindAudio : kKindImage;
            }
        }
        return std::nullopt;
    }

    Optional<int64_t> ArtInboxSeedOf(StringView provenance) {
        JsonTape tape;
        if (provenance.empty() || !tape.Parse(provenance)) {
            return std::nullopt;
        }
        const Optional<int64_t> seed = GetParamInt(JsonView(tape, 0), "seed");
        return seed && *seed >= 0 ? seed : std::nullopt;
    }

    String ArtInboxHexOf(const Sha256Digest& digest) {
        String text;
        for (const uint8_t byte : digest) {
            text += Format("{:02x}", byte);
        }
        return text;
    }

    ArtInboxSelection SelectArtInboxFiles(ArtGenGpuOrder& order) {
        const bool models = std::any_of(order.files.begin(), order.files.end(), [](const ArtGenGpuFile& file) { return ArtInboxKindOfFile(file.name) == kKindModel; });
        ArtInboxSelection selection;
        selection.skipped = order.refusedFiles;
        const auto skip = [&selection](const ArtGenGpuFile& file, StringView why) {
            ++selection.skipped;
            selection.reason = Format("{}: {}", file.name, why);
        };
        for (ArtGenGpuFile& file : order.files) {
            const Optional<StringView> kind = ArtInboxKindOfFile(file.name);
            if (AsciiText::EndsWithIgnoreCase(file.name, kArtInboxRawModelSuffix) || (models && kind != kKindModel)) {
                continue;
            }
            if (!kind) {
                skip(file, "it is no picture, sound or model");
            } else if (!ArtInboxSeedOf(file.provenance)) {
                skip(file, "it has no provenance with a seed");
            } else {
                selection.files.push_back(std::move(file));
            }
        }
        return selection;
    }

    bool ArtInboxFileHolds(const Path& path, uint64_t size, StringView sha256) {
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
                return ArtInboxHexOf(hasher.Finish()) == sha256;
            }
            hasher.Update(Span<const uint8_t>(chunk.data(), *read));
        }
    }

    bool ArtInboxBytesMatch(const ArtGenGpuFile& file, Span<const uint8_t> bytes) {
        return bytes.size() == file.size && ArtInboxHexOf(Sha256(bytes)) == file.sha256;
    }

    std::expected<void, String> WriteArtInboxBytes(const Path& folder, const ArtGenGpuFile& file, Span<const uint8_t> bytes) {
        return WriteFileAtomically((folder / file.name).View(), bytes);
    }

    std::expected<void, String> WriteArtInboxRecord(const Path& folder, const ArtGenGpuFile& file) {
        const Path record = folder / Format("{}{}", PathStem(file.name), kArtInboxRecordSuffix);
        return WriteFileAtomically(record.View(), StringView(RecordText(file.provenance)));
    }

}  // namespace BECore
