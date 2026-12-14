#include <BECore/Reflection/BinarySerializer.h>
#include <BECore/Reflection/XmlSerializer.h>
#include <BECore/Skeleton2D/SkeletonLoader.h>
#include <BECore/SkeletonTest/SkeletonTestData.h>
#include <Fuzz/FuzzSeeds.h>

namespace BECore::Fuzz {

    namespace {

        constexpr const char* kSkeletonFolder = "skeleton";

    }  // namespace

    void AddSkeletonSeeds(Vector<FuzzSeedFile>& seeds) {
        const SkeletonData arm = Tests::MakeArmSkeleton();

        XmlSerializer xml;
        if (xml.BeginObject(kSkeletonRootName)) {
            arm.Serialize(xml);
            xml.EndObject();
        }
        seeds.push_back({kSkeletonFolder, "arm.xml", TextBytes(xml.SaveToString())});

        BinarySerializer binary;
        if (binary.BeginObject(kSkeletonRootName)) {
            arm.Serialize(binary);
            binary.EndObject();
        }
        seeds.push_back({kSkeletonFolder, "arm.bin", binary.GetData()});
    }

}  // namespace BECore::Fuzz
