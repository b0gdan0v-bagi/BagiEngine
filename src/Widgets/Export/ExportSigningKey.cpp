#include "ExportSigningKey.h"

#include <BECore/File/File.h>
#include <BECore/File/HomeFolder.h>
#include <BECore/Utils/Base64.h>
#include <BECore/Utils/Environment.h>
#include <BECore/Utils/ScopeGuard.h>
#include <SDL3/SDL_time.h>
#include <SDL3/SDL_timer.h>
#include <Widgets/Export/ExportOutput.h>

#ifndef PLATFORM_WINDOWS
#include <cerrno>
#include <sys/stat.h>
#endif

#ifdef PLATFORM_MACOS
#include <Security/Security.h>
#include <Widgets/EditorLayout/Hardware/MacCoreFoundation.h>
#include <cstdlib>
#include <fcntl.h>
#include <unistd.h>
#endif

namespace BECore {

    namespace {

        /// Below the person's data
        constexpr StringView kKeyFolder = "BagiEngine/android-signing";
        /// Far above either file of a key
        constexpr size_t kMaxKeyFileBytes = 64 * 1024;

        constexpr uint8_t kTagInteger = 0x02;
        constexpr uint8_t kTagBitString = 0x03;
        constexpr uint8_t kTagOctetString = 0x04;
        constexpr uint8_t kTagNull = 0x05;
        constexpr uint8_t kTagObjectId = 0x06;
        constexpr uint8_t kTagUtf8String = 0x0C;
        constexpr uint8_t kTagUtcTime = 0x17;
        constexpr uint8_t kTagGeneralizedTime = 0x18;
        constexpr uint8_t kTagSequence = 0x30;
        constexpr uint8_t kTagSet = 0x31;
        /// [0] of a certificate, left out for version 1
        constexpr uint8_t kTagVersion = 0xA0;
        /// A length of this and above takes the long form
        constexpr uint8_t kLongLength = 0x80;
        constexpr uint8_t kSignBit = 0x80;

        constexpr uint8_t kOidRsaEncryption[] = {0x2A, 0x86, 0x48, 0x86, 0xF7, 0x0D, 0x01, 0x01, 0x01};
        constexpr uint8_t kOidSha256WithRsa[] = {0x2A, 0x86, 0x48, 0x86, 0xF7, 0x0D, 0x01, 0x01, 0x0B};
        constexpr uint8_t kOidCommonName[] = {0x55, 0x04, 0x03};

        /// RFC 5280: dates before this year are UTCTime, later ones GeneralizedTime
        constexpr int kGeneralizedTimeFromYear = 2050;
        constexpr StringView kSubjectName = "BagiEngine Android signing";
        constexpr StringView kPemBegin = "-----BEGIN CERTIFICATE-----";
        constexpr StringView kPemEnd = "-----END CERTIFICATE-----";
        constexpr size_t kPemLine = 64;
        constexpr StringView kPemBlanks = " \t\r\n\v\f";

        // --- DER -------------------------------------------------------------------------------------------

        /// One value of @p tag whose content is @p parts, one after another
        Vector<uint8_t> Der(uint8_t tag, Span<const Span<const uint8_t>> parts) {
            size_t length = 0;
            for (const Span<const uint8_t> part : parts) {
                length += part.size();
            }
            Vector<uint8_t> value;
            value.push_back(tag);
            if (length < kLongLength) {
                value.push_back(static_cast<uint8_t>(length));
            } else {
                uint8_t size = 0;
                for (size_t rest = length; rest != 0; rest >>= 8) {
                    ++size;
                }
                value.push_back(static_cast<uint8_t>(kLongLength | size));
                for (uint8_t at = size; at > 0; --at) {
                    value.push_back(static_cast<uint8_t>(length >> (8 * (at - 1))));
                }
            }
            for (const Span<const uint8_t> part : parts) {
                value.insert(value.end(), part.begin(), part.end());
            }
            return value;
        }

        Vector<uint8_t> DerValue(uint8_t tag, Span<const uint8_t> content) {
            const Span<const uint8_t> parts[] = {content};
            return Der(tag, parts);
        }

        /// The INTEGER of the big-endian number @p magnitude, which is not negative
        Vector<uint8_t> DerInteger(Span<const uint8_t> magnitude) {
            size_t at = 0;
            while (at < magnitude.size() && magnitude[at] == 0) {
                ++at;
            }
            magnitude = magnitude.subspan(at);
            // A zero byte keeps the sign bit clear, and a zero is one such byte
            const uint8_t zero[] = {0};
            const bool pad = magnitude.empty() || (magnitude.front() & kSignBit) != 0;
            const Span<const uint8_t> parts[] = {Span<const uint8_t>(zero, pad ? 1 : 0), magnitude};
            return Der(kTagInteger, parts);
        }

        Vector<uint8_t> DerAlgorithm(Span<const uint8_t> oid) {
            const Vector<uint8_t> name = DerValue(kTagObjectId, oid);
            const Vector<uint8_t> null = DerValue(kTagNull, {});
            const Span<const uint8_t> parts[] = {name, null};
            return Der(kTagSequence, parts);
        }

        Vector<uint8_t> DerBitString(Span<const uint8_t> content) {
            const uint8_t unusedBits[] = {0};
            const Span<const uint8_t> parts[] = {unusedBits, content};
            return Der(kTagBitString, parts);
        }

        /**
         * The values of DER bytes one after another. The first thing that is not what was asked for is kept in the error the readers of one parse
         * share, and every read after it gives nothing.
         */
        class DerReader {
        public:
            DerReader(Span<const uint8_t> data, const char*& error) : _data(data), _error(error) {}

            /// The content of the next value, which has @p tag; @p whole gets its bytes with the header
            Span<const uint8_t> Take(uint8_t tag, Span<const uint8_t>* whole = nullptr) {
                if (_error != nullptr) {
                    return {};
                }
                if (_at >= _data.size()) {
                    return Fail("the data ends early");
                }
                if (_data[_at] != tag) {
                    return Fail("an unexpected value");
                }
                size_t at = _at + 1;
                if (at >= _data.size()) {
                    return Fail("the data ends early");
                }
                size_t length = _data[at++];
                if ((length & kLongLength) != 0) {
                    const size_t size = length ^ kLongLength;
                    if (size == 0 || size > sizeof(uint32_t) || size > _data.size() - at) {
                        return Fail("a bad length");
                    }
                    length = 0;
                    for (size_t index = 0; index < size; ++index) {
                        length = (length << 8) | _data[at++];
                    }
                }
                if (length > _data.size() - at) {
                    return Fail("the data ends early");
                }
                if (whole != nullptr) {
                    *whole = _data.subspan(_at, at + length - _at);
                }
                _at = at + length;
                return _data.subspan(at, length);
            }

            DerReader Inside(uint8_t tag = kTagSequence) {
                return DerReader(Take(tag), _error);
            }

            [[nodiscard]] bool NextIs(uint8_t tag) const {
                return _error == nullptr && _at < _data.size() && _data[_at] == tag;
            }

            /// The big-endian bytes of a number that is not negative, with no leading zeros
            Span<const uint8_t> Integer() {
                Span<const uint8_t> content = Take(kTagInteger);
                if (_error != nullptr) {
                    return {};
                }
                if (content.empty() || (content.front() & kSignBit) != 0) {
                    return Fail("a number that is not positive");
                }
                while (!content.empty() && content.front() == 0) {
                    content = content.subspan(1);
                }
                return content;
            }

            void VersionZero() {
                const Span<const uint8_t> content = Take(kTagInteger);
                if (_error == nullptr && (content.size() != 1 || content.front() != 0)) {
                    Fail("an unknown version");
                }
            }

            void RsaAlgorithm() {
                const Span<const uint8_t> oid = Inside().Take(kTagObjectId);
                if (_error == nullptr && (oid.size() != sizeof(kOidRsaEncryption) || !eastl::equal(oid.begin(), oid.end(), kOidRsaEncryption))) {
                    Fail("not an RSA key");
                }
            }

            Span<const uint8_t> Fail(const char* reason) {
                if (_error == nullptr) {
                    _error = reason;
                }
                return {};
            }

        private:
            Span<const uint8_t> _data;
            const char*& _error;
            size_t _at = 0;
        };

        Vector<uint8_t> Bytes(Span<const uint8_t> data) {
            return Vector<uint8_t>(data.begin(), data.end());
        }

        /// UTCTime or GeneralizedTime of a moment in seconds since the Unix epoch
        Vector<uint8_t> DerTime(int64_t seconds) {
            SDL_DateTime date{};
            // A moment SDL cannot turn into a date stays zeros, which no reader takes for one
            (void)SDL_TimeToDateTime(SDL_SECONDS_TO_NS(seconds), &date, false);
            const bool generalized = date.year >= kGeneralizedTimeFromYear;
            const String year = generalized ? Format("{:04}", date.year) : Format("{:02}", date.year % 100);
            const String text = Format("{}{:02}{:02}{:02}{:02}{:02}Z", year, date.month, date.day, date.hour, date.minute, date.second);
            return DerValue(generalized ? kTagGeneralizedTime : kTagUtcTime, {reinterpret_cast<const uint8_t*>(text.data()), text.size()});
        }

#ifdef PLATFORM_MACOS

        constexpr int kModulusBits = 2048;
        constexpr int64_t kValidityDays = 10950;
        constexpr int64_t kSecondsPerDay = 24 * 60 * 60;
        constexpr StringView kStagePattern = ".android-signing-XXXXXX";
        constexpr StringView kStagedName = "key";

        /// The code alone: nothing the system could say about a key goes into a message
        String SecurityError(StringView what, CFErrorRef error) {
            const CfOwned<CFErrorRef> owned(error);
            return Format("{} (Security error {})", what, owned ? static_cast<int64_t>(CFErrorGetCode(owned.Get())) : int64_t{0});
        }

        CfOwned<CFDataRef> MakeData(Span<const uint8_t> bytes) {
            return CfOwned<CFDataRef>(CFDataCreate(kCFAllocatorDefault, bytes.data(), static_cast<CFIndex>(bytes.size())));
        }

        CfOwned<CFDictionaryRef> MakeDictionary(Span<const void*> keys, Span<const void*> values) {
            return CfOwned<CFDictionaryRef>(
                CFDictionaryCreate(kCFAllocatorDefault, keys.data(), values.data(), static_cast<CFIndex>(keys.size()), &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks));
        }

        /// The PKCS#1 form of @p key
        std::expected<Vector<uint8_t>, String> ExternalForm(SecKeyRef key) {
            CFErrorRef error = nullptr;
            const CfOwned<CFDataRef> data(SecKeyCopyExternalRepresentation(key, &error));
            if (!data) {
                return std::unexpected(SecurityError("the system cannot give the key's bytes", error));
            }
            const uint8_t* const bytes = CFDataGetBytePtr(data.Get());
            return Vector<uint8_t>(bytes, bytes + CFDataGetLength(data.Get()));
        }

        /// Neither the generated key nor an imported one is stored in a keychain
        std::expected<CfOwned<SecKeyRef>, String> GenerateKey() {
            const int bits = kModulusBits;
            const CfOwned<CFNumberRef> size(CFNumberCreate(kCFAllocatorDefault, kCFNumberIntType, &bits));
            const void* keys[] = {kSecAttrKeyType, kSecAttrKeySizeInBits};
            const void* values[] = {kSecAttrKeyTypeRSA, size.Get()};
            const CfOwned<CFDictionaryRef> attributes = MakeDictionary(keys, values);
            CFErrorRef error = nullptr;
            CfOwned<SecKeyRef> key(SecKeyCreateRandomKey(attributes.Get(), &error));
            if (!key) {
                return std::unexpected(SecurityError("the system cannot make a key", error));
            }
            return key;
        }

        std::expected<CfOwned<SecKeyRef>, String> ImportPrivateKey(Span<const uint8_t> pkcs1) {
            const void* keys[] = {kSecAttrKeyType, kSecAttrKeyClass};
            const void* values[] = {kSecAttrKeyTypeRSA, kSecAttrKeyClassPrivate};
            const CfOwned<CFDictionaryRef> attributes = MakeDictionary(keys, values);
            const CfOwned<CFDataRef> data = MakeData(pkcs1);
            CFErrorRef error = nullptr;
            CfOwned<SecKeyRef> key(SecKeyCreateWithData(data.Get(), attributes.Get(), &error));
            if (!key) {
                return std::unexpected(SecurityError("the system does not take the signing key", error));
            }
            return key;
        }

        std::expected<Vector<uint8_t>, String> SignWith(SecKeyRef key, Span<const uint8_t> data) {
            constexpr StringView kDamaged = "the signing key does not verify its own signature: the key file is damaged";
            const CfOwned<CFDataRef> message = MakeData(data);
            CFErrorRef error = nullptr;
            const CfOwned<CFDataRef> signature(SecKeyCreateSignature(key, kSecKeyAlgorithmRSASignatureMessagePKCS1v15SHA256, message.Get(), &error));
            if (!signature) {
                return std::unexpected(SecurityError("the system cannot sign with the signing key", error));
            }
            const CfOwned<SecKeyRef> publicKey(SecKeyCopyPublicKey(key));
            error = nullptr;
            // A damaged key file gives a signature no phone accepts, and a faulty half of it gives the key away
            if (!publicKey || !SecKeyVerifySignature(publicKey.Get(), kSecKeyAlgorithmRSASignatureMessagePKCS1v15SHA256, message.Get(), signature.Get(), &error)) {
                const CfOwned<CFErrorRef> owned(error);
                return std::unexpected(String(kDamaged));
            }
            const uint8_t* const bytes = CFDataGetBytePtr(signature.Get());
            return Vector<uint8_t>(bytes, bytes + CFDataGetLength(signature.Get()));
        }

        /// A new file that only its owner reads, from its first byte on, on the disk when this returns
        std::expected<void, String> WritePrivateFile(const Path& file, Span<const uint8_t> bytes) {
            const int descriptor = ::open(file.CStr(), O_WRONLY | O_CREAT | O_EXCL, S_IRUSR | S_IWUSR);
            if (descriptor < 0) {
                return std::unexpected(Format("cannot make {}: {}", file.View(), std::strerror(errno)));
            }
            size_t written = 0;
            while (written < bytes.size()) {
                const ssize_t count = ::write(descriptor, bytes.data() + written, bytes.size() - written);
                if (count >= 0) {
                    written += static_cast<size_t>(count);
                } else if (errno != EINTR) {
                    break;
                }
            }
            // The fsync of macOS leaves the bytes in the drive's cache, and a power loss could leave an empty file that counts as a key
            const bool stored = written == bytes.size() && (::fcntl(descriptor, F_FULLFSYNC) != -1 || ::fsync(descriptor) == 0);
            const int reason = errno;
            if (::close(descriptor) != 0 || !stored) {
                return std::unexpected(Format("cannot write {}: {}", file.View(), std::strerror(stored ? errno : reason)));
            }
            return {};
        }

        struct NewKey {
            /// PKCS#8
            Vector<uint8_t> key;
            String certificate;
        };

        std::expected<NewKey, String> GenerateSigningKey() {
            const auto key = GenerateKey();
            if (!key) {
                return std::unexpected(key.error());
            }
            const CfOwned<SecKeyRef> publicKey(SecKeyCopyPublicKey(key->Get()));
            if (!publicKey) {
                return std::unexpected(String("the system gives no public half of the new key"));
            }
            const auto publicBytes = ExternalForm(publicKey.Get());
            const auto privateBytes = ExternalForm(key->Get());
            if (!publicBytes || !privateBytes) {
                return std::unexpected(publicBytes ? privateBytes.error() : publicBytes.error());
            }
            uint64_t serial = 0;
            SDL_Time now = 0;
            if (SecRandomCopyBytes(kSecRandomDefault, sizeof(serial), &serial) != errSecSuccess || !SDL_GetCurrentTime(&now)) {
                return std::unexpected(String("the system gives no random number or no time for a certificate"));
            }
            // Positive in eight bytes, and never zero
            serial = (serial >> 1) | 1;
            const int64_t begin = now / static_cast<int64_t>(SDL_NS_PER_SECOND);
            const Vector<uint8_t> info = EncodeExportPublicKeyInfo(*publicBytes);
            const Vector<uint8_t> body = EncodeExportCertificateBody(info, serial, begin, begin + kValidityDays * kSecondsPerDay);
            const auto signature = SignWith(key->Get(), body);
            if (!signature) {
                return std::unexpected(signature.error());
            }
            return NewKey{.key = EncodeExportPrivateKey(*privateBytes), .certificate = EncodeExportCertificatePem(EncodeExportCertificate(body, *signature))};
        }

#endif

        /// Whether the file @p name of a key is in @p folder; an error when the system cannot tell, which is not a "no"
        std::expected<bool, String> FindKeyFile(const Path& folder, StringView name) {
            const Path file = folder / name;
#ifdef PLATFORM_WINDOWS
            return IsSymbolicLink(file.View()) || GetFileInfo(file).has_value();
#else
            // lstat: a link that leads nowhere, such as one to a disk that is not mounted, is the person's key all the same
            struct stat info;
            if (::lstat(file.CStr(), &info) == 0) {
                return true;
            }
            if (errno == ENOENT || errno == ENOTDIR) {
                return false;
            }
            return std::unexpected(Format("cannot look for your signing key in {}: {}", folder.View(), std::strerror(errno)));
#endif
        }

    }  // namespace

    Path GetExportKeyFolder() {
        const auto variable = [](const char* name) { return ReadEnvironmentVariable(name).value_or(String()); };
        const String profile = variable("USERPROFILE");
        const String posixHome = variable("HOME");
        const Path home = HomeFolder([&](StringView name) -> StringView { return name == "USERPROFILE" ? profile : posixHome; });
        const String set = variable(String(kExportKeyDirVariable).c_str());
        if (!set.empty()) {
            Path folder = ExpandHome(set, home);
            if (!folder.IsAbsolute()) {
                if (const auto current = CurrentDirectory()) {
                    folder = Path(*current) / folder;
                }
            }
            return WithoutTrailingSeparator(CanonicalOr(folder));
        }
#ifdef PLATFORM_WINDOWS
        const String appData = variable("APPDATA");
        if (!appData.empty()) {
            return Path(StringView(appData)) / kKeyFolder;
        }
        constexpr StringView kData = "AppData/Roaming";
#elif defined(PLATFORM_MACOS)
        constexpr StringView kData = "Library/Application Support";
#else
        constexpr StringView kData = ".local/share";
#endif
        return home.Empty() ? Path() : home / kData / kKeyFolder;
    }

    std::expected<bool, String> HasExportSigningKey(const Path& folder) {
        // An empty folder would make the names files of the working folder
        if (folder.Empty()) {
            return std::unexpected(Format("there is no folder for your signing key: set {}", kExportKeyDirVariable));
        }
        const auto hasKey = FindKeyFile(folder, kExportKeyName);
        const auto hasCertificate = FindKeyFile(folder, kExportCertificateName);
        if (!hasKey || !hasCertificate) {
            return std::unexpected(hasKey ? hasCertificate.error() : hasKey.error());
        }
        if (*hasKey != *hasCertificate) {
            const StringView there = *hasKey ? kExportKeyName : kExportCertificateName;
            const StringView missing = *hasKey ? kExportCertificateName : kExportKeyName;
            return std::unexpected(Format("{} has {} but no {}, and a signing key is both: put {} back from your copy of the folder. Without a copy, remove the folder for a new "
                                          "key; an app signed with the old one then gets no more updates",
                                          folder.View(), there, missing, missing));
        }
        return *hasKey;
    }

    std::expected<bool, String> MakeExportSigningKey(const Path& folder) {
        const auto has = HasExportSigningKey(folder);
        if (!has) {
            return std::unexpected(has.error());
        }
        if (*has) {
            return false;
        }
#ifdef PLATFORM_MACOS
        const auto made = GenerateSigningKey();
        if (!made) {
            return std::unexpected(made.error());
        }
        const Path target = WithoutTrailingSeparator(folder);
        const Path parent = target.Parent();
        const auto failed = [&target](StringView reason) { return std::unexpected(Format("cannot make your signing key in {}: {}", target.View(), reason)); };
        if (auto created = CreateDirectories(parent.View()); !created) {
            return failed(created.error());
        }
        // Beside the key folder, so that a rename puts it in place
        String stage((parent / kStagePattern).View());
        if (::mkdtemp(stage.data()) == nullptr) {
            return failed(std::strerror(errno));
        }
        // Left behind only when it cannot be removed, and then it holds nothing a later export reads
        const ScopeGuard removeStage([&stage] { (void)RemoveTree(stage); });
        const Path staged = Path(stage) / kStagedName;
        if (::mkdir(staged.CStr(), S_IRWXU) != 0 || ::chmod(staged.CStr(), S_IRWXU) != 0) {
            return failed(std::strerror(errno));
        }
        if (auto written = WritePrivateFile(staged / kExportKeyName, made->key); !written) {
            return failed(written.error());
        }
        const Span<const uint8_t> certificate(reinterpret_cast<const uint8_t*>(made->certificate.data()), made->certificate.size());
        if (auto written = WritePrivateFile(staged / kExportCertificateName, certificate); !written) {
            return failed(written.error());
        }
        // A rename takes the place of nothing but an empty folder, so a key that is there stays
        if (::rename(staged.CStr(), target.CStr()) != 0) {
            const int reason = errno;
            const auto meanwhile = HasExportSigningKey(target);
            if (!meanwhile) {
                return std::unexpected(meanwhile.error());
            }
            if (*meanwhile) {
                return false;
            }
            return std::unexpected(Format("cannot put your signing key into {}: a new key needs a folder that is empty or not there yet ({})", target.View(), std::strerror(reason)));
        }
        return true;
#else
        return std::unexpected(String("only the editor on macOS makes a signing key"));
#endif
    }

    Vector<uint8_t> EncodeExportPrivateKey(Span<const uint8_t> pkcs1) {
        const Vector<uint8_t> version = DerInteger({});
        const Vector<uint8_t> algorithm = DerAlgorithm(kOidRsaEncryption);
        const Vector<uint8_t> key = DerValue(kTagOctetString, pkcs1);
        const Span<const uint8_t> parts[] = {version, algorithm, key};
        return Der(kTagSequence, parts);
    }

    Vector<uint8_t> EncodeExportPublicKeyInfo(Span<const uint8_t> pkcs1) {
        const Vector<uint8_t> algorithm = DerAlgorithm(kOidRsaEncryption);
        const Vector<uint8_t> key = DerBitString(pkcs1);
        const Span<const uint8_t> parts[] = {algorithm, key};
        return Der(kTagSequence, parts);
    }

    Vector<uint8_t> EncodeExportCertificateBody(Span<const uint8_t> publicKeyInfo, uint64_t serial, int64_t notBefore, int64_t notAfter) {
        uint8_t serialBytes[sizeof(serial)];
        for (size_t index = 0; index < sizeof(serial); ++index) {
            serialBytes[index] = static_cast<uint8_t>(serial >> (8 * (sizeof(serial) - 1 - index)));
        }
        const Vector<uint8_t> number = DerInteger(serialBytes);
        const Vector<uint8_t> algorithm = DerAlgorithm(kOidSha256WithRsa);

        const Vector<uint8_t> attribute = DerValue(kTagObjectId, kOidCommonName);
        const Vector<uint8_t> value = DerValue(kTagUtf8String, {reinterpret_cast<const uint8_t*>(kSubjectName.data()), kSubjectName.size()});
        const Span<const uint8_t> pairParts[] = {attribute, value};
        const Vector<uint8_t> pair = Der(kTagSequence, pairParts);
        const Vector<uint8_t> set = DerValue(kTagSet, pair);
        const Vector<uint8_t> name = DerValue(kTagSequence, set);

        const Vector<uint8_t> begin = DerTime(notBefore);
        const Vector<uint8_t> end = DerTime(notAfter);
        const Span<const uint8_t> validityParts[] = {begin, end};
        const Vector<uint8_t> validity = Der(kTagSequence, validityParts);

        const Span<const uint8_t> parts[] = {number, algorithm, name, validity, name, publicKeyInfo};
        return Der(kTagSequence, parts);
    }

    Vector<uint8_t> EncodeExportCertificate(Span<const uint8_t> body, Span<const uint8_t> signature) {
        const Vector<uint8_t> algorithm = DerAlgorithm(kOidSha256WithRsa);
        const Vector<uint8_t> signatureBits = DerBitString(signature);
        const Span<const uint8_t> parts[] = {body, algorithm, signatureBits};
        return Der(kTagSequence, parts);
    }

    String EncodeExportCertificatePem(Span<const uint8_t> der) {
        const String text = Base64Encode(der);
        String pem = Format("{}\n", kPemBegin);
        for (size_t at = 0; at < text.size(); at += kPemLine) {
            pem.append(text.data() + at, eastl::min(kPemLine, text.size() - at));
            pem.push_back('\n');
        }
        pem += Format("{}\n", kPemEnd);
        return pem;
    }

    std::expected<ExportPrivateKey, String> ReadExportPrivateKey(Span<const uint8_t> pkcs8) {
        const char* error = nullptr;
        DerReader outer = DerReader(pkcs8, error).Inside();
        outer.VersionZero();
        outer.RsaAlgorithm();
        const Span<const uint8_t> pkcs1 = outer.Take(kTagOctetString);
        DerReader rsa = DerReader(pkcs1, error).Inside();
        // Version 1 would be a key of more than two primes
        rsa.VersionZero();
        const Span<const uint8_t> modulus = rsa.Integer();
        const Span<const uint8_t> exponent = rsa.Integer();
        // d, p, q, dP, dQ and qInv have to be there; Security reads them
        for (int index = 0; index < 6; ++index) {
            rsa.Integer();
        }
        if (error != nullptr) {
            return std::unexpected(String(error));
        }
        return ExportPrivateKey{.pkcs1 = Bytes(pkcs1), .modulus = Bytes(modulus), .exponent = Bytes(exponent)};
    }

    std::expected<ExportCertificate, String> ReadExportCertificate(StringView pem) {
        const size_t start = pem.find(kPemBegin.data(), 0, kPemBegin.size());
        const size_t end = start == StringView::npos ? StringView::npos : pem.find(kPemEnd.data(), start + kPemBegin.size(), kPemEnd.size());
        if (end == StringView::npos) {
            return std::unexpected(String("no PEM certificate in it"));
        }
        String text;
        for (const char byte : pem.substr(start + kPemBegin.size(), end - start - kPemBegin.size())) {
            if (kPemBlanks.find(byte) == StringView::npos) {
                text.push_back(byte);
            }
        }
        Vector<uint8_t> der;
        if (!Base64Decode({text.data(), text.size()}, der)) {
            return std::unexpected(String("its text is not Base64"));
        }

        const char* error = nullptr;
        DerReader certificate = DerReader(der, error).Inside();
        DerReader body = certificate.Inside();
        if (body.NextIs(kTagVersion)) {
            body.Take(kTagVersion);
        }
        body.Integer();
        // The signature algorithm, the issuer, the validity and the subject
        for (int index = 0; index < 4; ++index) {
            body.Take(kTagSequence);
        }
        Span<const uint8_t> info;
        DerReader publicKey(body.Take(kTagSequence, &info), error);
        publicKey.RsaAlgorithm();
        const Span<const uint8_t> bits = publicKey.Take(kTagBitString);
        if (error == nullptr && (bits.empty() || bits.front() != 0)) {
            publicKey.Fail("a bad public key");
        }
        DerReader numbers = DerReader(error == nullptr ? bits.subspan(1) : bits, error).Inside();
        const Span<const uint8_t> modulus = numbers.Integer();
        const Span<const uint8_t> exponent = numbers.Integer();
        if (error != nullptr) {
            return std::unexpected(String(error));
        }
        return ExportCertificate{.der = Bytes(der), .publicKeyInfo = Bytes(info), .modulus = Bytes(modulus), .exponent = Bytes(exponent)};
    }

    std::expected<ExportSigningKey, String> ExportSigningKey::Load(const Path& folder) {
        const auto has = HasExportSigningKey(folder);
        if (!has) {
            return std::unexpected(has.error());
        }
        if (!*has) {
            return std::unexpected(Format("there is no signing key in {}", folder.View()));
        }
        const Path keyFile = folder / kExportKeyName;
        const Path certificateFile = folder / kExportCertificateName;
        const auto keyBytes = ReadFileBytes(keyFile.View(), kMaxKeyFileBytes);
        const auto certificateText = ReadTextFile(certificateFile.View(), kMaxKeyFileBytes);
        if (!keyBytes || !certificateText) {
            return std::unexpected(keyBytes ? certificateText.error() : keyBytes.error());
        }
        auto key = ReadExportPrivateKey(*keyBytes);
        if (!key) {
            return std::unexpected(Format("{} is not an unencrypted PKCS#8 RSA private key: {}", keyFile.View(), key.error()));
        }
        auto certificate = ReadExportCertificate({certificateText->data(), certificateText->size()});
        if (!certificate) {
            return std::unexpected(Format("{} is not a PEM certificate of an RSA key: {}", certificateFile.View(), certificate.error()));
        }
        if (certificate->modulus != key->modulus || certificate->exponent != key->exponent) {
            return std::unexpected(Format("{} is not the certificate of the key in {}", certificateFile.View(), keyFile.View()));
        }
        return ExportSigningKey(eastl::move(*key), eastl::move(*certificate));
    }

    std::expected<Vector<uint8_t>, String> ExportSigningKey::Sign(Span<const uint8_t> data) const {
#ifdef PLATFORM_MACOS
        const auto key = ImportPrivateKey(_key.pkcs1);
        if (!key) {
            return std::unexpected(key.error());
        }
        return SignWith(key->Get(), data);
#else
        (void)data;
        return std::unexpected(String("only the editor on macOS signs with the signing key"));
#endif
    }

}  // namespace BECore
