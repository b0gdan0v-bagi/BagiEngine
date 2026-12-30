#include <BECore/ExportSignatureCheck.h>
#include <BECore/File/File.h>
#include <BECore/Utils/Base64.h>
#include <BECore/Utils/ScopeGuard.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <SDL3/SDL_stdinc.h>
#include <SDL3/SDL_time.h>
#include <SDL3/SDL_timer.h>
#include <Widgets/Export/ExportOutput.h>
#include <Widgets/Export/ExportSigningKey.h>
#include <gtest/gtest.h>

#ifndef PLATFORM_WINDOWS
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace BECore::Tests {

    namespace {

        /// An `RSAPrivateKey` of PKCS#1 with numbers small enough to write out: the modulus 0xC5, the exponent 65537
        constexpr uint8_t kSmallPrivateKey[] = {0x30, 0x1E, 0x02, 0x01, 0x00, 0x02, 0x02, 0x00, 0xC5, 0x02, 0x03, 0x01, 0x00, 0x01, 0x02, 0x01,
                                                0x05, 0x02, 0x01, 0x07, 0x02, 0x01, 0x0B, 0x02, 0x01, 0x0D, 0x02, 0x01, 0x11, 0x02, 0x01, 0x13};
        constexpr uint8_t kSmallPublicKey[] = {0x30, 0x09, 0x02, 0x02, 0x00, 0xC5, 0x02, 0x03, 0x01, 0x00, 0x01};
        constexpr uint8_t kOtherPublicKey[] = {0x30, 0x09, 0x02, 0x02, 0x00, 0xC7, 0x02, 0x03, 0x01, 0x00, 0x01};

        /// Made with `openssl req -x509 -sha384`: version 3 with extensions, as `keytool` makes a certificate
        constexpr StringView kForeignCertificate = R"(-----BEGIN CERTIFICATE-----
MIIB5zCCAVCgAwIBAgIUaToot09QGfad23OdtrjVEthy6e4wDQYJKoZIhvcNAQEM
BQAwFTETMBEGA1UEAwwKT3RoZXIgdG9vbDAgFw0yNjEyMjYwNzQ2NDRaGA8yMTI2
MTIwMjA3NDY0NFowFTETMBEGA1UEAwwKT3RoZXIgdG9vbDCBnzANBgkqhkiG9w0B
AQEFAAOBjQAwgYkCgYEA9bF5OpvHe3okUTcDGkLpGwDbjLzG1PwUh7U0r3JWOVmG
dlUrggfM35x/LFn2mrrvJ1Jmae8jW7H/4N+LUGvjNUEDrmdGVpm3k39ok5u2domg
PHlc+X6hyVtH3krWPsDGgDmkQp7wZFDFT2VeGHwzlpxvcrNEYMU4L8UKi5oDEgkC
AwEAAaMyMDAwHQYDVR0OBBYEFGae/yljWimk5ATaYHte+N2a4PtgMA8GA1UdEwEB
/wQFMAMBAf8wDQYJKoZIhvcNAQEMBQADgYEAXb/dcqTkrVVSOlRgox4BSRDuFXQs
D4bYh7RLrZvsGlUoU46KqSZPZy5yHocl+z0+yA8FziLgSqbQ1tNOd2nfOtdFhk5S
uWQnSxqeVHNtWxOZg6i1h2Ipc0z2thmBmHl9lQ5JCo5YMfJN4ys5ZqaNycH2RlcF
9BSrpWgWVxhRnV4=
-----END CERTIFICATE-----
)";
        constexpr StringView kForeignPublicKeyInfo =
            "MIGfMA0GCSqGSIb3DQEBAQUAA4GNADCBiQKBgQD1sXk6m8d7eiRRNwMaQukbANuMvMbU/BSHtTSvclY5WYZ2VSuCB8zfnH8sWfaauu8nUmZp7yNbsf/g34tQa+M1QQOuZ0ZWmbeTf2iTm7Z2iaA8eVz5fqHJW0feStY+"
            "wMaAOaRCnvBkUMVPZV4YfDOWnG9ys0RgxTgvxQqLmgMSCQIDAQAB";

        /// Noon UTC of 28 December, in seconds since the Unix epoch
        int64_t EndOfYear(int year) {
            const SDL_DateTime date{.year = year, .month = 12, .day = 28, .hour = 12};
            SDL_Time time = 0;
            EXPECT_TRUE(SDL_DateTimeToTime(&date, &time));
            return time / static_cast<int64_t>(SDL_NS_PER_SECOND);
        }

        bool Holds(const Vector<uint8_t>& data, StringView part) {
            const auto found = eastl::search(data.begin(), data.end(), part.begin(), part.end(), [](uint8_t byte, char ch) { return byte == static_cast<uint8_t>(ch); });
            return found != data.end();
        }

        /// A certificate of the PKCS#1 public key @p key with a signature no one checks
        Vector<uint8_t> Certificate(Span<const uint8_t> key) {
            const uint8_t signature[] = {1, 2, 3};
            const Vector<uint8_t> info = EncodeExportPublicKeyInfo(key);
            return EncodeExportCertificate(EncodeExportCertificateBody(info, 1, EndOfYear(2030), EndOfYear(2040)), signature);
        }

        Vector<String> EntryNames(const Path& folder) {
            Vector<String> names;
            const auto listed = WalkDirectory(folder.View(), WalkMode::Folder, [&names](StringView name, FileKind) {
                names.emplace_back(name.data(), name.size());
                return true;
            });
            EXPECT_TRUE(listed.has_value()) << folder.CStr();
            return names;
        }

        class ExportSigningKeyTest : public ::testing::Test {
        protected:
            void WriteBytes(const Path& file, Span<const uint8_t> bytes) const {
                WriteFile(file, {reinterpret_cast<const char*>(bytes.data()), bytes.size()});
            }

            void WriteKey(Span<const uint8_t> publicKey) const {
                WriteBytes(_keys / kExportKeyName, EncodeExportPrivateKey(kSmallPrivateKey));
                const String pem = EncodeExportCertificatePem(Certificate(publicKey));
                WriteFile(_keys / kExportCertificateName, {pem.data(), pem.size()});
            }

            TestTempFolder _folder{"export_signing_key"};
            /// Never the person's own folder
            Path _keys{Path(_folder.PathOf("data")) / "BagiEngine" / "android-signing"};
        };

    }  // namespace

    TEST_F(ExportSigningKeyTest, ADateFrom2050OnIsWrittenInFull) {
        const Vector<uint8_t> info = EncodeExportPublicKeyInfo(kSmallPublicKey);

        const Vector<uint8_t> before = EncodeExportCertificateBody(info, 1, EndOfYear(2019), EndOfYear(2049));
        const Vector<uint8_t> after = EncodeExportCertificateBody(info, 1, EndOfYear(2020), EndOfYear(2050));

        EXPECT_TRUE(Holds(before, "\x17\x0d"
                                  "491228120000Z"));
        EXPECT_TRUE(Holds(after, "\x18\x0f"
                                 "20501228120000Z"));
    }

    TEST_F(ExportSigningKeyTest, WhatIsWrittenReadsBack) {
        const auto key = ReadExportPrivateKey(EncodeExportPrivateKey(kSmallPrivateKey));
        const Vector<uint8_t> der = Certificate(kSmallPublicKey);
        const String pem = EncodeExportCertificatePem(der);
        const auto certificate = ReadExportCertificate({pem.data(), pem.size()});

        ASSERT_TRUE(key.has_value()) << key.error().c_str();
        ASSERT_TRUE(certificate.has_value()) << certificate.error().c_str();
        EXPECT_EQ(key->pkcs1, Vector<uint8_t>(eastl::begin(kSmallPrivateKey), eastl::end(kSmallPrivateKey)));
        EXPECT_EQ(key->modulus, Vector<uint8_t>{0xC5});
        EXPECT_EQ(key->exponent, (Vector<uint8_t>{0x01, 0x00, 0x01}));
        EXPECT_EQ(certificate->der, der);
        EXPECT_EQ(certificate->publicKeyInfo, EncodeExportPublicKeyInfo(kSmallPublicKey));
        EXPECT_EQ(certificate->modulus, key->modulus);
        EXPECT_EQ(certificate->exponent, key->exponent);
    }

    TEST_F(ExportSigningKeyTest, ACertificateOfAnotherToolIsRead) {
        const auto certificate = ReadExportCertificate(kForeignCertificate);

        ASSERT_TRUE(certificate.has_value()) << certificate.error().c_str();
        EXPECT_EQ(Base64Encode(certificate->publicKeyInfo), String(kForeignPublicKeyInfo.data(), kForeignPublicKeyInfo.size()));
        EXPECT_EQ(certificate->modulus.size(), 128u);
    }

    TEST_F(ExportSigningKeyTest, BytesThatAreNoKeyOrCertificateAreRefused) {
        const Vector<uint8_t> key = EncodeExportPrivateKey(kSmallPrivateKey);
        for (size_t size = 0; size < key.size(); ++size) {
            EXPECT_FALSE(ReadExportPrivateKey({key.data(), size}).has_value()) << size;
        }
        const Vector<uint8_t> certificate = Certificate(kSmallPublicKey);
        for (size_t size = 0; size < certificate.size(); ++size) {
            const String cut = EncodeExportCertificatePem({certificate.data(), size});
            EXPECT_FALSE(ReadExportCertificate({cut.data(), cut.size()}).has_value()) << size;
        }
        EXPECT_FALSE(ReadExportCertificate("no certificate").has_value());
        EXPECT_FALSE(ReadExportCertificate("-----BEGIN CERTIFICATE-----\n!!!!\n-----END CERTIFICATE-----\n").has_value());
    }

    TEST_F(ExportSigningKeyTest, HalfAKeyIsRefusedAndNotMadeWhole) {
        for (const StringView present : {kExportKeyName, kExportCertificateName}) {
            MakeEmptyDirectory(_keys);
            WriteFile(_keys / present, "half");

            const auto made = MakeExportSigningKey(_keys);

            ASSERT_FALSE(made.has_value()) << present.data();
            EXPECT_NE(made.error().find("a signing key is both"), String::npos) << made.error().c_str();
            EXPECT_EQ(ReadFile(_keys / present), "half");
            EXPECT_NE(PathExists(_keys / kExportKeyName), PathExists(_keys / kExportCertificateName));
        }
    }

    TEST_F(ExportSigningKeyTest, AKeyThatIsThereIsNeverReplaced) {
        MakeDirectory(_keys);
        WriteFile(_keys / kExportKeyName, "theirs");
        WriteFile(_keys / kExportCertificateName, "theirs too");

        const auto made = MakeExportSigningKey(_keys);
        const auto loaded = ExportSigningKey::Load(_keys);

        ASSERT_TRUE(made.has_value()) << made.error().c_str();
        EXPECT_FALSE(*made);
        EXPECT_EQ(ReadFile(_keys / kExportKeyName), "theirs");
        EXPECT_EQ(ReadFile(_keys / kExportCertificateName), "theirs too");
        ASSERT_FALSE(loaded.has_value());
        EXPECT_NE(loaded.error().find("is not an unencrypted PKCS#8 RSA private key"), String::npos) << loaded.error().c_str();
    }

#ifndef PLATFORM_WINDOWS
    TEST_F(ExportSigningKeyTest, LinksThatLeadNowhereAreAKey) {
        MakeDirectory(_keys);
        const Path disk(_folder.PathOf("unmounted"));
        CreateSymlink(_keys / kExportKeyName, disk / kExportKeyName);
        CreateSymlink(_keys / kExportCertificateName, disk / kExportCertificateName);

        const auto has = HasExportSigningKey(_keys);
        const auto made = MakeExportSigningKey(_keys);

        ASSERT_TRUE(has.has_value()) << has.error().c_str();
        EXPECT_TRUE(*has);
        ASSERT_TRUE(made.has_value()) << made.error().c_str();
        EXPECT_FALSE(*made);
        EXPECT_TRUE(IsSymbolicLink((_keys / kExportKeyName).View()));
    }

    TEST_F(ExportSigningKeyTest, AFolderThatCannotBeReadIsNotOneWithNoKey) {
        if (::geteuid() == 0) {
            GTEST_SKIP() << "root reads every folder";
        }
        MakeDirectory(_keys);
        WriteKey(kSmallPublicKey);
        ASSERT_EQ(::chmod(_keys.CStr(), 0), 0);
        const ScopeGuard restore([this] { (void)::chmod(_keys.CStr(), S_IRWXU); });

        const auto has = HasExportSigningKey(_keys);

        ASSERT_FALSE(has.has_value());
        EXPECT_NE(has.error().find(Format("cannot look for your signing key in {}: ", _keys.View())), String::npos) << has.error().c_str();
    }
#endif

    TEST_F(ExportSigningKeyTest, TheCertificateHasToBeThatOfTheKey) {
        MakeDirectory(_keys);
        WriteKey(kSmallPublicKey);
        const auto matching = ExportSigningKey::Load(_keys);
        WriteKey(kOtherPublicKey);
        const auto other = ExportSigningKey::Load(_keys);

        ASSERT_TRUE(matching.has_value()) << matching.error().c_str();
        ASSERT_FALSE(other.has_value());
        EXPECT_NE(other.error().find("is not the certificate of the key"), String::npos) << other.error().c_str();
    }

    TEST_F(ExportSigningKeyTest, AVariableNamesAnotherFolder) {
        const String name(kExportKeyDirVariable.data(), kExportKeyDirVariable.size());
        Optional<String> previous;
        if (const char* const value = SDL_getenv(name.c_str())) {
            previous = String(value);
        }

        SDL_unsetenv_unsafe(name.c_str());
        const Path standard = GetExportKeyFolder();
        SDL_setenv_unsafe(name.c_str(), _folder.PathOf("mine/").c_str(), 1);
        const Path named = GetExportKeyFolder();
        if (previous) {
            SDL_setenv_unsafe(name.c_str(), previous->c_str(), 1);
        } else {
            SDL_unsetenv_unsafe(name.c_str());
        }

        EXPECT_TRUE(standard.View().ends_with("/BagiEngine/android-signing")) << standard.CStr();
        EXPECT_EQ(named, Path(OsWeaklyCanonical(Path(_folder.PathOf("mine")))));
    }

    TEST_F(ExportSigningKeyTest, NoExportRemovesAFolderThatHoldsTheKey) {
        const Path root(OsWeaklyCanonical(Path(_folder.PathOf(""))));
        const Path output = root / "out";
        const PackagedContentRoots roots{.engine = root / "engine", .app = root / "app"};
        const auto resolve = [&](const Path& keyFolder) { return ResolveExportOutput(output, output, root / "project", roots, root / "bundle", keyFolder); };
        WriteFile(output / PackageLayout::kMarkerFile, "Game\n");
        MakeDirectory(output / "sub" / "keys");
        MakeDirectory(root / "elsewhere" / "keys");
        // One link leads into the output folder from outside, one lies in it and leads out
        CreateSymlink(root / "into", output / "sub");
        CreateSymlink(output / "away", root / "elsewhere");

        for (const Path& keys : {output / "sub" / "keys", root / "into" / "keys", output / "away" / "keys", root / "out.partial" / "keys", root / "out.previous" / "keys"}) {
            const auto refused = resolve(keys);

            ASSERT_FALSE(refused.has_value()) << keys.CStr();
            EXPECT_NE(refused.error().find("the signing key cannot lie in the output folder"), String::npos) << refused.error().c_str();
        }
        const auto taken = resolve(root / "elsewhere" / "keys");
        EXPECT_TRUE(taken.has_value()) << taken.error().c_str();
    }

#ifdef PLATFORM_MACOS

    namespace {

        uint32_t Mode(const Path& path) {
            struct stat info{};
            EXPECT_EQ(::stat(path.CStr(), &info), 0) << path.CStr();
            return info.st_mode & 0777u;
        }

    }  // namespace

    TEST_F(ExportSigningKeyTest, TheMadeKeyReadsBackAndSigns) {
        const auto made = MakeExportSigningKey(_keys);
        ASSERT_TRUE(made.has_value()) << made.error().c_str();
        const Vector<uint8_t> keyBytes = ReadFileBytes(_keys / kExportKeyName);
        const auto again = MakeExportSigningKey(_keys);
        const auto key = ExportSigningKey::Load(_keys);
        ASSERT_TRUE(key.has_value()) << key.error().c_str();
        const uint8_t data[] = {'s', 'i', 'g', 'n', 'e', 'd'};
        const auto signature = key->Sign(data);
        ASSERT_TRUE(signature.has_value()) << signature.error().c_str();

        EXPECT_TRUE(*made);
        ASSERT_TRUE(again.has_value()) << again.error().c_str();
        EXPECT_FALSE(*again);
        EXPECT_EQ(ReadFileBytes(_keys / kExportKeyName), keyBytes);
        EXPECT_EQ(signature->size(), 256u);
        const Vector<uint8_t>& der = key->GetCertificate().der;
        EXPECT_TRUE(SystemVerifies(der, data, *signature));
        // The certificate signs itself: after its own header of 4 bytes lies the body, again with 4 bytes of header, and at its end the signature
        ASSERT_GT(der.size(), 8u + signature->size());
        const size_t body = 4 + (size_t{der[6]} << 8 | der[7]);
        EXPECT_TRUE(SystemVerifies(der, {der.data() + 4, body}, {der.data() + der.size() - signature->size(), signature->size()}));

        EXPECT_EQ(Mode(_keys), 0700u);
        EXPECT_EQ(Mode(_keys / kExportKeyName), 0600u);
        EXPECT_EQ(Mode(_keys / kExportCertificateName), 0600u);
        EXPECT_EQ(EntryNames(_keys.Parent()), Vector<String>{"android-signing"});
    }

    TEST_F(ExportSigningKeyTest, AFolderTakesANewKeyOnlyWhenItIsEmptyOrMissing) {
        const Path taken = Path(_folder.PathOf("taken"));
        WriteFile(taken / "other.txt", "mine");
        MakeDirectory(_keys);

        const auto refused = MakeExportSigningKey(taken);
        const auto made = MakeExportSigningKey(_keys);

        ASSERT_FALSE(refused.has_value());
        EXPECT_NE(refused.error().find("empty or not there yet"), String::npos) << refused.error().c_str();
        EXPECT_EQ(EntryNames(taken), Vector<String>{"other.txt"});
        ASSERT_TRUE(made.has_value()) << made.error().c_str();
        EXPECT_TRUE(*made);
    }

    TEST_F(ExportSigningKeyTest, ADamagedKeySignsNothing) {
        const auto made = MakeExportSigningKey(_keys);
        ASSERT_TRUE(made.has_value()) << made.error().c_str();
        Vector<uint8_t> bytes = ReadFileBytes(_keys / kExportKeyName);
        // In the last number, qInv, which the signature of the whole key is put together with
        bytes[bytes.size() - 2] ^= 1;
        WriteBytes(_keys / kExportKeyName, bytes);

        const auto key = ExportSigningKey::Load(_keys);
        ASSERT_TRUE(key.has_value()) << key.error().c_str();
        const auto signature = key->Sign(bytes);

        ASSERT_FALSE(signature.has_value());
    }

#endif

}  // namespace BECore::Tests
