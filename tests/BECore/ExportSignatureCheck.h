#pragma once

#include <BECore/Types/Types.h>
#include <cstdint>

#ifdef PLATFORM_MACOS
#include <Security/Security.h>
#include <Widgets/EditorLayout/Hardware/MacCoreFoundation.h>

namespace BECore::Tests {

    /// Whether the system accepts @p signature of @p data under the key of the certificate @p der, which it has to parse for that
    inline bool SystemVerifies(Span<const uint8_t> der, Span<const uint8_t> data, Span<const uint8_t> signature) {
        const auto copy = [](Span<const uint8_t> bytes) { return CfOwned<CFDataRef>(CFDataCreate(kCFAllocatorDefault, bytes.data(), static_cast<CFIndex>(bytes.size()))); };
        const CfOwned<CFDataRef> certificateData = copy(der);
        const CfOwned<SecCertificateRef> certificate(SecCertificateCreateWithData(kCFAllocatorDefault, certificateData.Get()));
        if (!certificate) {
            return false;
        }
        const CfOwned<SecKeyRef> key(SecCertificateCopyKey(certificate.Get()));
        const CfOwned<CFDataRef> message = copy(data);
        const CfOwned<CFDataRef> expected = copy(signature);
        return key && SecKeyVerifySignature(key.Get(), kSecKeyAlgorithmRSASignatureMessagePKCS1v15SHA256, message.Get(), expected.Get(), nullptr);
    }

}  // namespace BECore::Tests

#endif  // PLATFORM_MACOS
