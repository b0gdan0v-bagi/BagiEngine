#include <BECore/File/File.h>
#include <BECore/Save/SaveGame.h>
#include <BECore/Save/ScriptStore.h>
#include <Common/NativePath.h>
#include <Fuzz/FuzzProbeAccess.h>
#include <Fuzz/FuzzTargets.h>
#include <cmath>
#include <random>

namespace BECore::Fuzz {

    namespace {

        constexpr StringView kSlot = "fuzz";
        constexpr StringView kStoreSlot = "store";

        /// The game the loads below belong to; a seed of another game is a refusal
        constexpr SaveSchema kSchema = kFuzzSaveSchema;
        constexpr StringView kGame = kSchema.game;

        /// The slot folder of the process, made on the first input and removed when the process ends normally
        class SlotWorkspace {
        public:
            SlotWorkspace() : _service(_fileSystem) {
                const String tag = Format("{:08x}", std::random_device{}());
                const Path temp = Tests::SystemTempFolder();
                FUZZ_CHECK(!temp.Empty());
                _directory = temp / Format("BagiFuzzSave_{}", tag);
                [[maybe_unused]] const auto ignored = RemoveTree(_directory);
                FUZZ_CHECK(_service.Initialize(_directory));
            }

            ~SlotWorkspace() {
                [[maybe_unused]] const auto ignored = RemoveTree(_directory);
            }

            SlotWorkspace(const SlotWorkspace&) = delete;
            SlotWorkspace& operator=(const SlotWorkspace&) = delete;

            SaveGameService& Service() {
                return _service;
            }

        private:
            FileSystem _fileSystem;
            SaveGameService _service;
            Path _directory;
        };

        SlotWorkspace& Workspace() {
            static SlotWorkspace workspace;
            return workspace;
        }

        bool IsFileContentError(SaveErrorKind kind) {
            return kind == SaveErrorKind::Corrupt || kind == SaveErrorKind::WrongGame || kind == SaveErrorKind::VersionTooNew || kind == SaveErrorKind::VersionTooOld;
        }

        void CheckSlot(SaveGameService& service, const Vector<uint8_t>& bytes) {
            FUZZ_CHECK(service.WriteSlot(kSlot, bytes).has_value());

            // The same file as read back: what the service stores is what it was given
            const auto stored = service.ReadSlot(kSlot);
            FUZZ_CHECK(stored.has_value());
            FUZZ_CHECK(*stored == bytes);

            const auto peek = service.Peek(kSlot);
            if (!peek.has_value()) {
                FUZZ_CHECK(peek.error().kind == SaveErrorKind::Corrupt);
                FUZZ_CHECK(!peek.error().detail.empty());
            }

            const ProbeState untouched = MakeFilledProbe();
            const uint64_t untouchedDigest = DigestProbe(untouched);
            ProbeState state = untouched;
            bool readerCalled = false;
            const auto loaded = service.Load(kSlot, kSchema, [&](IDeserializer& reader) {
                readerCalled = true;
                state.Deserialize(reader);
            });

            if (loaded.has_value()) {
                // A load that succeeded read a file that Peek read too, of this game and a version the schema accepts
                FUZZ_CHECK(readerCalled);
                FUZZ_CHECK(peek.has_value());
                FUZZ_CHECK(loaded->game == peek->game);
                FUZZ_CHECK(loaded->version == peek->version);
                FUZZ_CHECK(StringView(loaded->game) == kGame);
                FUZZ_CHECK(loaded->version >= kSchema.minVersion && loaded->version <= kSchema.version);
            } else {
                FUZZ_CHECK(IsFileContentError(loaded.error().kind));
                FUZZ_CHECK(!loaded.error().detail.empty());
                // A file Peek could not read is not loaded; a refusal on the game or the version is made before the reader is called
                if (loaded.error().kind != SaveErrorKind::Corrupt) {
                    FUZZ_CHECK(!readerCalled);
                    FUZZ_CHECK(DigestProbe(state) == untouchedDigest);
                }
            }
            if (!peek.has_value()) {
                FUZZ_CHECK(!loaded.has_value());
                FUZZ_CHECK(!readerCalled);
            }

            // The reflected overload gives the same verdict as the callback
            ProbeState direct = untouched;
            const auto again = service.Load(kSlot, kSchema, direct);
            FUZZ_CHECK(again.has_value() == loaded.has_value());
            if (again.has_value()) {
                FUZZ_CHECK(DigestProbe(direct) == DigestProbe(state));
            } else {
                FUZZ_CHECK(again.error().kind == loaded.error().kind);
            }
        }

        /// The same bytes as the file of the script store: what it reads is within its limits and survives its own writer
        void CheckScriptStore(SaveGameService& service, const Vector<uint8_t>& bytes) {
            FUZZ_CHECK(service.WriteSlot(kStoreSlot, bytes).has_value());
            const auto resolve = [&service] { return ScriptStoreLocation{service.GetDirectory(), String(kStoreSlot)}; };

            ScriptStore store;
            store.SetLocationResolver(resolve);
            FUZZ_CHECK(store.GetValues().size() <= ScriptStoreLimits::kMaxValues);
            for (const auto& [name, value] : store.GetValues()) {
                FUZZ_CHECK(!name.empty() && name.size() <= ScriptStoreLimits::kMaxNameBytes);
                const double* number = std::get_if<double>(&value);
                FUZZ_CHECK(number == nullptr || std::isfinite(*number));
                const String* text = std::get_if<String>(&value);
                FUZZ_CHECK(text == nullptr || text->size() <= ScriptStoreLimits::kMaxTextBytes);
            }

            // Reading alone writes nothing, a damaged file included
            store.Flush(WriteDurability::Flushed);
            const auto stored = service.ReadSlot(kStoreSlot);
            FUZZ_CHECK(stored.has_value() && *stored == bytes);

            if (store.GetValues().empty()) {
                FUZZ_CHECK(store.Set(kStoreSlot, true).has_value());
            } else {
                const String first = store.GetValues().begin()->first;
                FUZZ_CHECK(store.Remove(first));
            }
            store.Flush(WriteDurability::Flushed);
            ScriptStore again;
            again.SetLocationResolver(resolve);
            FUZZ_CHECK(again.GetValues() == store.GetValues());
        }

    }  // namespace

    void FuzzSaveEnvelope(const uint8_t* data, size_t size) {
        SaveGameService& service = Workspace().Service();
        const Vector<uint8_t> bytes(data, data + size);
        CheckSlot(service, bytes);
        CheckScriptStore(service, bytes);

        const Vector<uint8_t> repaired = WithTrueBinaryHeader(data, size);
        if (!repaired.empty()) {
            CheckSlot(service, repaired);
            CheckScriptStore(service, repaired);
        }
    }

    namespace {

        /// The bytes of the slot kSlot after @p write put it into an empty folder of its own
        Vector<uint8_t> WrittenSlotBytes(FunctionRef<void(SaveGameService&)> write) {
            const String tag = Format("{:08x}", std::random_device{}());
            const Path temp = Tests::SystemTempFolder();
            FUZZ_CHECK(!temp.Empty());
            const Path directory = temp / Format("BagiFuzzSeed_{}", tag);
            Vector<uint8_t> bytes;
            {
                FileSystem fileSystem;
                SaveGameService service(fileSystem);
                if (service.Initialize(directory)) {
                    write(service);
                    if (auto read = service.ReadSlot(kSlot); read.has_value()) {
                        bytes = std::move(*read);
                    }
                }
            }
            [[maybe_unused]] const auto ignored = RemoveTree(directory);
            return bytes;
        }

    }  // namespace

    Vector<uint8_t> MakeSaveFileBytes(StringView game, uint32_t version) {
        return WrittenSlotBytes([&](SaveGameService& service) { FUZZ_CHECK(service.Save(kSlot, SaveSchema{game, version, version}, MakeFilledProbe()).has_value()); });
    }

    Vector<uint8_t> MakeScriptStoreFileBytes() {
        return WrittenSlotBytes([](SaveGameService& service) {
            ScriptStore store;
            store.SetLocationResolver([&service] { return ScriptStoreLocation{service.GetDirectory(), String(kSlot)}; });
            FUZZ_CHECK(store.Set("muted", true).has_value());
            FUZZ_CHECK(store.Set("best", 1234.5).has_value());
            FUZZ_CHECK(store.Set("player", StringView("Ann")).has_value());
            store.Flush(WriteDurability::Flushed);
        });
    }

}  // namespace BECore::Fuzz
