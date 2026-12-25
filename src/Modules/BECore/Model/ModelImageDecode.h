#pragma once

#include <BECore/Model/ModelRenderData.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/RefCounted/RefCounted.h>
#include <BECore/Utils/PassKey.h>
#include <TaskSystem/Task.h>
#include <atomic>

namespace BECore {

    /**
     * @brief The images of one model decoded on a pool thread, for ModelRenderData::Create() to upload on the main one
     *
     * It works on a copy of the encoded images, so it holds no resource: a model given up may leave the cache while it runs. Dropping the
     * handle abandons it at any time: the task holds the request itself and writes into nothing else, and a decode that has not begun
     * decodes nothing.
     */
    class ModelImageDecode final : public RefCountedAtomic {
    public:
        /// Starts the decode of @p images, ModelData::images, with @p decode, IRenderer::GetPoolImageDecoder()
        [[nodiscard]] static IntrusivePtr<ModelImageDecode> Start(Span<const ModelImage> images, ImageDecodeFunction decode);

        ModelImageDecode(PassKey<ModelImageDecode>, Span<const ModelImage> images, ImageDecodeFunction decode) : _encoded(images.begin(), images.end()), _decode(decode) {}

        /// Whether the pixels are there; true from then on
        [[nodiscard]] bool IsDone() const {
            return _done.load(std::memory_order_acquire);
        }

        /// Once IsDone() and once
        [[nodiscard]] ModelPixels Take() {
            ASSERT(IsDone());
            return std::move(_pixels);
        }

    private:
        static Task<void> DecodeInBackground(IntrusivePtr<ModelImageDecode> request);
        /// Apart from the coroutine, which may carry no memory tag
        void Decode();

        Vector<ModelImage> _encoded;  // the task's once it runs
        const ImageDecodeFunction _decode;
        ModelPixels _pixels;  // written by the task before _done and read only after it
        std::atomic<bool> _done{false};
    };

}  // namespace BECore
