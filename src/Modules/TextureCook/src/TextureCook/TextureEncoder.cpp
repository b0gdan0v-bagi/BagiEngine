#include "TextureEncoder.h"

#include <CoreSDL/CookedTexture.h>
#include <basisu/encoder/basisu_comp.h>

namespace BECore {

    namespace {

        basisu::image MakeImage(Span<const uint8_t> rgba, uint32_t width, uint32_t height) {
            return basisu::image(rgba.data(), width, height, static_cast<uint32_t>(MipChain::kTexelBytes));
        }

        void AddKeyValue(basisu::basis_compressor_params& params, StringView key, StringView value) {
            basist::add_key_value(params.m_key_values, ToStdString(key), ToStdString(value));
        }

    }  // namespace

    std::expected<Vector<uint8_t>, String> EncodeCookedTexture(const RgbaImage& image, const MipChain& chain, StringView sourceKey) {
        if (image.width == 0 || image.height == 0 || image.pixels.size() != MipChain::ChainBytes(image.width, image.height, 1) || chain.GetWidth(0) != image.width ||
            chain.GetHeight(0) != image.height) {
            return std::unexpected(String("the picture and its mip chain do not fit together"));
        }

        // Before the encoder's own call of it, which is not safe beside a reader on another thread
        EnsureTranscoderInit();
        basisu::basisu_encoder_init();

        basisu::job_pool jobs(std::max(Thread::HardwareConcurrency(), 1u));
        basisu::basis_compressor_params params;
        params.m_pJob_pool = &jobs;
        params.set_format_mode(basist::basis_tex_format::cUASTC_LDR_4x4);
        params.m_pack_uastc_ldr_4x4_flags = basisu::cPackUASTCLevelDefault;
        params.set_srgb_options(true);
        params.m_source_images.push_back(MakeImage({image.pixels.data(), image.pixels.size()}, image.width, image.height));
        if (chain.GetLevelCount() > 1) {
            basisu::vector<basisu::image> levels;
            for (uint32_t level = 1; level < chain.GetLevelCount(); ++level) {
                levels.push_back(MakeImage(chain.GetLevel(level), chain.GetWidth(level), chain.GetHeight(level)));
            }
            params.m_source_mipmap_images.push_back(levels);
        }
        params.m_create_ktx2_file = true;
        params.m_ktx2_uastc_supercompression = basist::KTX2_SS_ZSTANDARD;
        params.m_status_output = false;
        AddKeyValue(params, kCookedSourceKeyName, sourceKey);
        const String digestPlace(kCookedDigestLength, '0');
        AddKeyValue(params, kCookedDigestKeyName, digestPlace);

        const auto compressor = MakeUnique<basisu::basis_compressor>();
        if (!compressor->init(params)) {
            return std::unexpected(String("the encoder refuses the picture"));
        }
        if (const auto code = compressor->process(); code != basisu::basis_compressor::cECSuccess) {
            return std::unexpected(Format("the encoder failed with code {}", static_cast<int>(code)));
        }

        const basisu::uint8_vec& output = compressor->get_output_ktx2_file();
        Vector<uint8_t> file(output.data(), output.data() + output.size());
        if (auto sealed = SealCookedTexture({file.data(), file.size()}); !sealed) {
            return std::unexpected(std::move(sealed.error()));
        }
        return file;
    }

}  // namespace BECore
