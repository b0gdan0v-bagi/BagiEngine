#include "ModelImageDecode.h"

#include <BECore/Memory/MemTag.h>
#include <TaskSystem/Awaitables.h>
#include <TaskSystem/TaskManager.h>

namespace BECore {

    IntrusivePtr<ModelImageDecode> ModelImageDecode::Start(Span<const ModelImage> images, ImageDecodeFunction decode) {
        IntrusivePtr<ModelImageDecode> request = New<ModelImageDecode>(PassKey<ModelImageDecode>{}, images, decode);
        TaskManager::GetInstance().Run(DecodeInBackground(request), TaskPriority::Normal, ThreadType::Background, BE_TASK_LABEL("Decode model images"));
        return request;
    }

    Task<void> ModelImageDecode::DecodeInBackground(IntrusivePtr<ModelImageDecode> request) {
        // A single-thread build runs a task's first slice inside Run(): yielding puts the decode under the frame budget
        co_await Yield();
        // The task's is the only handle left: nobody waits for these pixels
        if (request->GetRefCount() == 1) {
            co_return;
        }
        {
            BE_MEM_TAG(Resource);
            request->_pixels = DecodeModelImages({request->_encoded.data(), request->_encoded.size()}, request->_decode);
            request->_encoded = {};
        }
        request->_done.store(true, std::memory_order_release);
    }

}  // namespace BECore
