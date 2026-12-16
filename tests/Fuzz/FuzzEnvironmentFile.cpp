#include <BECore/Renderer/Environment/EnvironmentFile.h>
#include <BECore/Utils/Sha256.h>
#include <Fuzz/FuzzChecks.h>
#include <Fuzz/FuzzTargets.h>

namespace BECore::Fuzz {

    namespace {

        /// What an accepted file promises: data a loader may trust, which the writer turns back into the very bytes it was read from
        void CheckVerdict(const Vector<uint8_t>& file) {
            const std::expected<EnvironmentData, String> data = ReadEnvironmentFile({file.data(), file.size()});
            if (!data) {
                FUZZ_CHECK(IsTidyMessage(data.error()));
                return;
            }
            FUZZ_CHECK(data->Validate().has_value());
            FUZZ_CHECK(HasEnvironmentSourceKey({file.data(), file.size()}));

            const Optional<String> key = ReadEnvironmentSourceKey({file.data(), file.size()});
            FUZZ_CHECK(key.has_value() && key->size() <= kEnvironmentMaxKeyLength);
            FUZZ_CHECK(WriteEnvironmentFile(*data, *key) == file);

            // The header's sizes add up to the file's length, so a file one byte short is refused
            const Vector<uint8_t> cut(file.begin(), file.end() - 1);
            FUZZ_CHECK(!ReadEnvironmentFile({cut.data(), cut.size()}).has_value());
        }

    }  // namespace

    void FuzzEnvironmentFile(const uint8_t* data, size_t size) {
        // Buffers of exactly the input's size, so a read past it is the sanitizer's finding
        const Vector<uint8_t> file(data, data + size);
        CheckVerdict(file);

        // A mutated file fails its digest before anything else is looked at: sealed again, the fields reach the checks behind it
        if (size > sizeof(Sha256Digest)) {
            Vector<uint8_t> sealed = file;
            const Sha256Digest digest = Sha256({sealed.data(), sealed.size() - sizeof(Sha256Digest)});
            std::copy(digest.begin(), digest.end(), sealed.end() - sizeof(Sha256Digest));
            CheckVerdict(sealed);
        }

        // The key lookup of the cook runs over any bytes, whole or damaged
        const Optional<String> key = ReadEnvironmentSourceKey({file.data(), file.size()});
        FUZZ_CHECK(key.has_value() == HasEnvironmentSourceKey({file.data(), file.size()}));
        FUZZ_CHECK(!key || key->size() <= std::min(size, kEnvironmentMaxKeyLength));
    }

}  // namespace BECore::Fuzz
