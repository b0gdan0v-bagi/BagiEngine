#include "WebGlFrameStorage.h"

#include <BECore/Logger/LogEvent.h>
#include <CoreWebGl/WebGlShaderTable.h>
#include <CoreWebGl/WebGlStorage.h>
#include <GLES3/gl3.h>

namespace BECore {

    namespace {

        constexpr size_t kTexelFloats = 4;
        constexpr size_t kTexelBytes = kTexelFloats * sizeof(float);

    }  // namespace

    void WebGlFrameStorage::Destroy() {
        for (Vector<Block>& set : _blocks) {
            for (const Block& block : set) {
                glDeleteTextures(1, &block.texture);
            }
            set.clear();
        }
        _current = 0;
        _used = 0;
    }

    void WebGlFrameStorage::BeginFrame() {
        _current = (_current + 1) % _blocks.size();
        _used = 0;
    }

    uint32_t WebGlFrameStorage::Add(Span<const std::byte> bytes, uint32_t maxSide) {
        const size_t texels = (bytes.size() + kTexelBytes - 1) / kTexelBytes;
        const size_t rows = (texels + kWebGlStorageRowTexels - 1) / kWebGlStorageRowTexels;
        Vector<Block>& set = _blocks[_current];
        if (_used == set.size()) {
            set.push_back({});
        }
        Block& block = set[_used];
        if (rows > block.rows) {
            const auto height = static_cast<uint32_t>(std::min<size_t>(std::max<size_t>(rows, 2 * size_t{block.rows}), maxSide));
            const uint32_t texture = rows <= maxSide ? CreateWebGlTexture(GL_RGBA32F, kWebGlStorageRowTexels, height, 1) : 0;
            if (texture == 0) {
                LOG_ERROR("WebGL: no storage texture for {} bytes can be made", bytes.size());
                return 0;
            }
            // A float texture takes no linear filter: with one it is incomplete and reads as zeros
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
            // No draw of this frame reads this block yet, and GL keeps a deleted texture for the draws made of it before
            glDeleteTextures(1, &block.texture);
            block = {texture, height};
        }

        _upload.clear();
        _upload.resize(texels * kTexelFloats, 0.0f);
        std::memcpy(_upload.data(), bytes.data(), bytes.size());
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, block.texture);
        const size_t fullRows = texels / kWebGlStorageRowTexels;
        if (fullRows > 0) {
            glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, kWebGlStorageRowTexels, static_cast<GLsizei>(fullRows), GL_RGBA, GL_FLOAT, _upload.data());
        }
        if (const size_t rest = texels % kWebGlStorageRowTexels; rest > 0) {
            glTexSubImage2D(GL_TEXTURE_2D, 0, 0, static_cast<GLint>(fullRows), static_cast<GLsizei>(rest), 1, GL_RGBA, GL_FLOAT, _upload.data() + fullRows * kWebGlStorageRowTexels * kTexelFloats);
        }
        ++_used;
        return block.texture;
    }

    uint64_t WebGlFrameStorage::GetCapacity() const {
        uint64_t bytes = 0;
        for (const Vector<Block>& set : _blocks) {
            for (const Block& block : set) {
                bytes += uint64_t{block.rows} * kWebGlStorageRowTexels * kTexelBytes;
            }
        }
        return bytes;
    }

}  // namespace BECore
