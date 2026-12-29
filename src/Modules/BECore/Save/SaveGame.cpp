#include "SaveGame.h"

#include <BECore/File/File.h>
#include <BECore/Memory/ScratchArena.h>
#include <BECore/Reflection/BinaryDeserializer.h>
#include <BECore/Reflection/BinarySerializer.h>
#include <BECore/Save/SaveStorage.h>
#include <BECore/Utils/AsciiText.h>
#include <EASTL/sort.h>

namespace BECore {

    namespace {

        std::unexpected<SaveError> MakeError(SaveErrorKind kind, String detail) {
            return std::unexpected(SaveError{kind, std::move(detail)});
        }

        std::unexpected<SaveError> NotInitializedError() {
            return MakeError(SaveErrorKind::NotInitialized, "The save folder is not set up: call SaveGameService::Initialize() first");
        }

        std::unexpected<SaveError> InvalidSlotNameError(StringView slot) {
            return MakeError(SaveErrorKind::InvalidSlotName,
                             Format("'{}' is not a slot name: use 1 to {} characters of A-Z, a-z, 0-9, '_' and '-', and no Windows device name such as nul or com1", slot, kMaxSlotNameLength));
        }

        // The names of the entries of the envelope (see SaveGameService::Save)
        constexpr StringView kEnvelopeObject = "save";
        constexpr StringView kEnvelopeGame = "game";
        constexpr StringView kEnvelopeVersion = "version";
        constexpr StringView kEnvelopeState = "state";

        String FirstErrorOr(const IDeserializer& deserializer, StringView fallback) {
            if (!deserializer.HasErrors()) {
                return String(fallback);
            }
            const DeserializeError& error = deserializer.GetErrors().front();
            return Format("{} (at '{}')", error.errorMessage, error.path);
        }

        // A save is about 1 KB, so the bytes of a slot normally live in the call's scratch scope; the bound is the config's (XmlDocument), a bigger
        // slot is read to the heap so the thread's scratch arena does not keep its chunk
        constexpr size_t kMaxScratchSaveBytes = size_t{256} * 1024;

        /// The bytes of the slot file: in @p arena up to kMaxScratchSaveBytes (valid until the caller's ScratchScope ends), else on the heap
        std::expected<ScratchFileBytes, SaveError> ReadSlotScratch(const Path& path, LinearArena& arena) {
            auto bytes = ReadFileBytesScratch(path, arena, kMaxScratchSaveBytes, ReaderLimits::kMaxBinaryStreamBytes);
            if (!bytes) {
                return MakeError(SaveErrorKind::ReadFailed, std::move(bytes.error()));
            }
            return std::move(*bytes);
        }

        /// Leaves @p deserializer inside the object `save`, so Load goes on with `state`.
        /// The deserializer only views @p bytes: both callers declare their scratch scope and bytes before the deserializer, so they outlive it.
        std::expected<SaveInfo, SaveError> OpenEnvelope(BinaryDeserializer& deserializer, Span<const uint8_t> bytes, StringView slot) {
            if (!deserializer.LoadFromView(bytes.data(), bytes.size())) {
                return MakeError(SaveErrorKind::Corrupt, Format("The save in slot '{}' is not a valid file: {}", slot, FirstErrorOr(deserializer, "unreadable data")));
            }
            if (!deserializer.BeginObject(kEnvelopeObject)) {
                return MakeError(SaveErrorKind::Corrupt, Format("The file in slot '{}' is not a save: it has no '{}' object", slot, kEnvelopeObject));
            }

            SaveInfo info;
            if (!deserializer.ReadAttribute(kEnvelopeGame, info.game)) {
                return MakeError(SaveErrorKind::Corrupt, Format("The save in slot '{}' has no usable '{}': {}", slot, kEnvelopeGame, FirstErrorOr(deserializer, "the entry is missing")));
            }
            if (!deserializer.ReadAttribute(kEnvelopeVersion, info.version)) {
                return MakeError(SaveErrorKind::Corrupt, Format("The save in slot '{}' has no usable '{}': {}", slot, kEnvelopeVersion, FirstErrorOr(deserializer, "the entry is missing")));
            }
            return info;
        }

    }  // namespace

    SaveGameService::SaveGameService(FileSystem& fileSystem) : _fileSystem(fileSystem) {}

    bool SaveGameService::Initialize(const Path& directory) {
        if (directory.Empty()) {
            return false;
        }

        // Not AbsoluteNormalPath: it keeps a relative path when the working folder is unknown, and a relative save folder is no save folder
        std::expected<String, String> absoluteText = AbsolutePath(directory.View());
        if (!absoluteText) {
            return false;
        }
        Path absolute(eastl::move(*absoluteText));

        const Optional<FileInfo> info = CreateDirectories(absolute.View()) ? GetFileInfo(absolute.View()) : Optional<FileInfo>{};
        if (!info || info->kind != FileKind::Directory) {
            LOG_ERROR("SaveGameService: cannot use '{}' as the save folder", absolute.View());
            return false;
        }

        // A second call replaces the mount of the first, so reads never come from the old folder
        const PoolString mountPoint = SaveMount::point;
        _fileSystem.Unmount(mountPoint);
        _initialized = _fileSystem.Mount(mountPoint, absolute);
        _directory = _initialized ? eastl::move(absolute) : Path{};
        return _initialized;
    }

    bool SaveGameService::IsValidSlotName(StringView slot) {
        return !slot.empty() && slot.size() <= kMaxSlotNameLength && eastl::all_of(slot.begin(), slot.end(), AsciiText::IsNameCharacter) && !PathIsDeviceName(slot);
    }

    Path SaveGameService::MakePath(StringView slot, StringView suffix) const {
        return _directory / Format("{}{}", slot, suffix);
    }

    Path SaveGameService::ResolveSlot(StringView slot) const {
        const String virtualPath = Format("{}/{}{}", kSaveMountPoint, slot, kSaveExtension);
        Path resolved = _fileSystem.ResolvePath(virtualPath);

        // ResolvePath falls back to the content roots and the working directory: a file of the same relative path there is not a save
        if (resolved.Empty() || !IsSameFile(resolved.Parent().View(), _directory.View()).value_or(false)) {
            return {};
        }
        return resolved;
    }

    std::expected<void, SaveError> SaveGameService::WriteSlot(StringView slot, const Vector<uint8_t>& bytes, WriteDurability durability) {
        if (!_initialized) {
            return NotInitializedError();
        }
        if (!IsValidSlotName(slot)) {
            return InvalidSlotNameError(slot);
        }

        if (bytes.size() > ReaderLimits::kMaxBinaryStreamBytes) {
            // A save the reader would refuse is no save: say so now and keep the old one
            return MakeError(SaveErrorKind::WriteFailed, Format("The save for slot '{}' is {} bytes, over the limit of {}", slot, bytes.size(), ReaderLimits::kMaxBinaryStreamBytes));
        }

        const Path target = MakePath(slot, kSaveExtension);
        auto written = WriteFileAtomically(target, Span<const uint8_t>(bytes.data(), bytes.size()), durability);
        if (!written) {
            return MakeError(SaveErrorKind::WriteFailed, std::move(written.error()));
        }
        NotifySaveChanged();
        return {};
    }

    std::expected<Path, SaveError> SaveGameService::FindSlotFile(StringView slot) const {
        if (!_initialized) {
            return NotInitializedError();
        }
        if (!IsValidSlotName(slot)) {
            return InvalidSlotNameError(slot);
        }

        Path path = ResolveSlot(slot);
        if (path.Empty()) {
            return MakeError(SaveErrorKind::NotFound, Format("No save in slot '{}'", slot));
        }
        return path;
    }

    std::expected<Vector<uint8_t>, SaveError> SaveGameService::ReadSlot(StringView slot) const {
        const auto path = FindSlotFile(slot);
        if (!path) {
            return std::unexpected(path.error());
        }

        auto bytes = ReadFileBytes(*path, ReaderLimits::kMaxBinaryStreamBytes);
        if (!bytes) {
            return MakeError(SaveErrorKind::ReadFailed, std::move(bytes.error()));
        }
        return std::move(*bytes);
    }

    std::expected<void, SaveError> SaveGameService::Save(StringView slot, const SaveSchema& schema, FunctionRef<void(ISerializer&)> writeState, WriteDurability durability) {
        BE_PROFILE_SCOPE("SaveGame::Save");
        if (!_initialized) {
            return NotInitializedError();
        }
        if (!IsValidSlotName(slot)) {
            return InvalidSlotNameError(slot);
        }

        BinarySerializer serializer;
        serializer.BeginObject(kEnvelopeObject);
        serializer.WriteAttribute(kEnvelopeGame, schema.game);
        serializer.WriteAttribute(kEnvelopeVersion, schema.version);
        serializer.BeginObject(kEnvelopeState);
        writeState(serializer);
        serializer.EndObject();
        serializer.EndObject();
        if (const StringView limit = serializer.GetLimitError(); !limit.empty()) {
            return MakeError(SaveErrorKind::WriteFailed, Format("The save for slot '{}' cannot be read back: {}", slot, limit));
        }
        return WriteSlot(slot, serializer.GetData(), durability);
    }

    std::expected<SaveInfo, SaveError> SaveGameService::Load(StringView slot, const SaveSchema& schema, FunctionRef<void(IDeserializer&)> readState) const {
        BE_PROFILE_SCOPE("SaveGame::Load");
        // The deserializer views the bytes and readState runs while they are alive: both end with this call. No co_await here
        ScratchScope scratch;
        const auto path = FindSlotFile(slot);
        if (!path) {
            return std::unexpected(path.error());
        }
        const auto bytes = ReadSlotScratch(*path, scratch.GetArena());
        if (!bytes) {
            return std::unexpected(bytes.error());
        }

        BinaryDeserializer deserializer;
        auto info = OpenEnvelope(deserializer, bytes->Bytes(), slot);
        if (!info) {
            return info;
        }
        if (info->game != schema.game) {
            return MakeError(SaveErrorKind::WrongGame, Format("The save in slot '{}' belongs to the app '{}', not '{}'", slot, IDeserializer::QuotableValue(info->game), schema.game));
        }
        if (info->version > schema.version) {
            return MakeError(SaveErrorKind::VersionTooNew, Format("The save in slot '{}' has version {}, this app reads up to {}", slot, info->version, schema.version));
        }
        if (info->version < schema.minVersion) {
            return MakeError(SaveErrorKind::VersionTooOld, Format("The save in slot '{}' has version {}, this app reads from {}", slot, info->version, schema.minVersion));
        }

        if (!deserializer.BeginObject(kEnvelopeState)) {
            return MakeError(SaveErrorKind::Corrupt, Format("The save in slot '{}' has no '{}' object", slot, kEnvelopeState));
        }
        readState(deserializer);
        deserializer.EndObject();
        deserializer.EndObject();
        if (deserializer.HasErrors()) {
            return MakeError(SaveErrorKind::Corrupt, Format("The state in slot '{}' cannot be read: {}", slot, FirstErrorOr(deserializer, "unknown error")));
        }
        return info;
    }

    std::expected<SaveInfo, SaveError> SaveGameService::Peek(StringView slot) const {
        ScratchScope scratch;
        const auto path = FindSlotFile(slot);
        if (!path) {
            return std::unexpected(path.error());
        }
        const auto bytes = ReadSlotScratch(*path, scratch.GetArena());
        if (!bytes) {
            return std::unexpected(bytes.error());
        }
        BinaryDeserializer deserializer;
        return OpenEnvelope(deserializer, bytes->Bytes(), slot);
    }

    bool SaveGameService::Exists(StringView slot) const {
        if (!_initialized || !IsValidSlotName(slot)) {
            return false;
        }
        const Path path = ResolveSlot(slot);
        if (path.Empty()) {
            return false;
        }
        return IsRegularFile(path.View());
    }

    bool SaveGameService::Delete(StringView slot) {
        if (!Exists(slot)) {
            return false;
        }
        const bool removed = RemoveFile(ResolveSlot(slot).View()).has_value();
        if (removed) {
            NotifySaveChanged();
        }
        return removed;
    }

    Vector<PoolString> SaveGameService::List() const {
        Vector<PoolString> slots;
        if (!_initialized) {
            return slots;
        }

        const StringView extensions[] = {kSaveExtension};
        const String prefix = Format("{}/", kSaveMountPoint);
        const Vector<PoolString> files = _fileSystem.EnumerateFiles(SaveMount::point, extensions);
        Vector<StringView> names;
        names.reserve(files.size());
        for (const PoolString& file : files) {
            // "saves/<slot>.save": a file in a subfolder or with a name that is not a slot name is not a save of this service
            StringView name = file.ToStringView();
            if (!name.starts_with(prefix) || !name.ends_with(kSaveExtension)) {
                continue;
            }
            name.remove_prefix(prefix.size());
            name.remove_suffix(kSaveExtension.size());
            if (IsValidSlotName(name)) {
                // A view into the text of the file's pool entry, which lives as long as the pool
                names.push_back(name);
            }
        }

        slots.resize(names.size());
        PoolString::InternBatch(Span<const StringView>(names.data(), names.size()), Span<PoolString>(slots.data(), slots.size()));
        eastl::sort(slots.begin(), slots.end(), [](const PoolString& a, const PoolString& b) { return a.ToStringView() < b.ToStringView(); });
        return slots;
    }

}  // namespace BECore
