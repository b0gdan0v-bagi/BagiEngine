#pragma once

#include <BECore/File/Path.h>
#include <BECore/Types/Types.h>
#include <cstdint>
#include <expected>

namespace BECore {

    // The person's own key for the APKs of their projects (`tools/export/android/CLAUDE.md`, "The signing key"). `tools/export/android_signing.py` and
    // `rsa_key.py` find, make and read the same files for the script, so the two change together. The DER and PEM forms are read and written on every
    // platform; a key is made and signs only on macOS, by the system's Security framework. No error text holds bytes of a key

    inline constexpr StringView kExportKeyDirVariable = "BAGI_ANDROID_KEY_DIR";
    inline constexpr StringView kExportKeyName = "key.pk8";
    inline constexpr StringView kExportCertificateName = "cert.pem";

    /// Whether this system makes a key and signs with it
#ifdef PLATFORM_MACOS
    inline constexpr bool kExportCanSign = true;
#else
    inline constexpr bool kExportCanSign = false;
#endif

    /// Where the key lies, or will: the folder kExportKeyDirVariable names, else the one in the person's data. Empty when the system names no home
    [[nodiscard]] Path GetExportKeyFolder();

    /**
     * @brief Whether @p folder holds a key; a file of it that is a link is there, also one that leads nowhere.
     *
     * An error for half of one, which is never made whole with a new key, and on POSIX for a folder the system cannot look into
     */
    [[nodiscard]] std::expected<bool, String> HasExportSigningKey(const Path& folder);

    /**
     * @brief Makes a key in @p folder when there is none; true when this call made it. A key that is there is never replaced.
     *
     * Both files appear together or not at all, readable by their owner alone
     */
    [[nodiscard]] std::expected<bool, String> MakeExportSigningKey(const Path& folder);

    // --- the DER and PEM forms -----------------------------------------------------------------------------

    struct ExportPrivateKey {
        /// PKCS#1 `RSAPrivateKey`, the form Security takes
        Vector<uint8_t> pkcs1;
        /// Big-endian with no leading zeros
        Vector<uint8_t> modulus;
        Vector<uint8_t> exponent;
    };

    struct ExportCertificate {
        Vector<uint8_t> der;
        /// The DER of its `SubjectPublicKeyInfo`
        Vector<uint8_t> publicKeyInfo;
        Vector<uint8_t> modulus;
        Vector<uint8_t> exponent;
    };

    /// PKCS#8, unencrypted, around the PKCS#1 key @p pkcs1
    [[nodiscard]] Vector<uint8_t> EncodeExportPrivateKey(Span<const uint8_t> pkcs1);

    /// The `SubjectPublicKeyInfo` around the PKCS#1 `RSAPublicKey` @p pkcs1
    [[nodiscard]] Vector<uint8_t> EncodeExportPublicKeyInfo(Span<const uint8_t> pkcs1);

    /// What a certificate signs: version 1 (it has no extensions), its subject its own issuer, the times as seconds since the Unix epoch
    [[nodiscard]] Vector<uint8_t> EncodeExportCertificateBody(Span<const uint8_t> publicKeyInfo, uint64_t serial, int64_t notBefore, int64_t notAfter);

    /// The certificate of @p body with its SHA-256 RSA @p signature
    [[nodiscard]] Vector<uint8_t> EncodeExportCertificate(Span<const uint8_t> body, Span<const uint8_t> signature);

    [[nodiscard]] String EncodeExportCertificatePem(Span<const uint8_t> der);

    /// An unencrypted PKCS#8 RSA key; the error says what is wrong
    [[nodiscard]] std::expected<ExportPrivateKey, String> ReadExportPrivateKey(Span<const uint8_t> pkcs8);

    /// The first certificate of a PEM text, of any version and signature algorithm, for an RSA key
    [[nodiscard]] std::expected<ExportCertificate, String> ReadExportCertificate(StringView pem);

    // --- the key of a folder -------------------------------------------------------------------------------

    class ExportSigningKey {
    public:
        /// The two files of @p folder, the certificate being that of the key
        [[nodiscard]] static std::expected<ExportSigningKey, String> Load(const Path& folder);

        [[nodiscard]] const ExportCertificate& GetCertificate() const {
            return _certificate;
        }

        /// The PKCS#1 v1.5 signature of the SHA-256 of @p data, verified with the public key before it is returned
        [[nodiscard]] std::expected<Vector<uint8_t>, String> Sign(Span<const uint8_t> data) const;

    private:
        ExportSigningKey(ExportPrivateKey key, ExportCertificate certificate) : _key(eastl::move(key)), _certificate(eastl::move(certificate)) {}

        ExportPrivateKey _key;
        ExportCertificate _certificate;
    };

}  // namespace BECore
