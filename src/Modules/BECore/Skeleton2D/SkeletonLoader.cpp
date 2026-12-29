#include "SkeletonLoader.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/IDeserializer.h>
#include <BECore/Reflection/OpenDeserializer.h>
#include <BECore/Skeleton2D/SkeletonResource.h>
#include <BECore/Skeleton2D/SkeletonValidate.h>
#include <Generated/SkeletonLoader.gen.hpp>

namespace BECore {

    std::expected<SkeletonData, String> ReadSkeletonData(IDeserializer& deserializer) {
        SkeletonData data;
        if (!deserializer.BeginObject(kSkeletonRootName)) {
            return std::unexpected(String("no 'skeleton' object in the file"));
        }
        data.Deserialize(deserializer);
        deserializer.EndObject();
        if (deserializer.HasErrors()) {
            const DeserializeError& first = deserializer.GetErrors().front();
            return std::unexpected(Format("{}: {}", first.path, first.errorMessage));
        }
        if (auto valid = ValidateSkeleton(data); !valid) {
            return std::unexpected(std::move(valid.error()));
        }
        return data;
    }

    SkeletonLoader::SkeletonLoader() : BackgroundResourceLoader(BE_TASK_LABEL("Load skeleton")) {}

    bool SkeletonLoader::CanLoad(StringView extension) const {
        return extension == ".skeleton.xml" || extension == ".skeleton.bin";
    }

    IntrusivePtr<IResource> SkeletonLoader::Load(PoolString path) {
        BE_PROFILE_SCOPE("SkeletonLoader::Load");
        auto opened = OpenDeserializer(path.ToStringView());
        if (!opened) {
            LOG_ERROR("SkeletonLoader: cannot open '{}': {}", path.ToStringView(), opened.error());
            return SkeletonResource::CreateFailed(path);
        }

        auto skeleton = ReadSkeletonData(**opened);
        if (!skeleton) {
            LOG_ERROR("SkeletonLoader: '{}': {}", path.ToStringView(), skeleton.error());
            return SkeletonResource::CreateFailed(path);
        }
        // Warnings only: an error is the refusal above
        LogDeserializeErrors(path.ToStringView(), **opened);
        return SkeletonResource::Create(path, std::move(*skeleton));
    }

}  // namespace BECore
