#include <Common/GlbBuilder.h>
#include <Fuzz/FuzzSeeds.h>

namespace BECore::Fuzz {

    namespace {

        constexpr const char* kLayoutFolder = "gltf_layout";

        void Add(Vector<FuzzSeedFile>& seeds, const char* name, StringView json) {
            seeds.push_back({kLayoutFolder, name, Tests::MakeGlb(json, {})});
        }

    }  // namespace

    void AddLayoutSeeds(Vector<FuzzSeedFile>& seeds) {
        Add(seeds, "pieces.glb",
            R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0,3]}],"meshes":[{"primitives":[]}],"nodes":[)"
            R"({"name":"Room","children":[1,2]},)"
            R"({"name":"Wall","mesh":0,"translation":[2,0,0],"rotation":[0,0.7071068,0,0.7071068],"extras":{"model":"wall"}},)"
            R"({"name":"Wall.001","mesh":0,"translation":[-2,0,0],"scale":[1,2,1],"extras":{"model":"wall"}},)"
            R"({"name":"Floor","mesh":0}]})");
        Add(seeds, "camera_lights.glb",
            R"({"asset":{"version":"2.0"},"extensionsUsed":["KHR_lights_punctual"],"extensionsRequired":["KHR_lights_punctual"],)"
            R"("cameras":[{"type":"perspective","perspective":{"yfov":0.7,"znear":0.1,"zfar":100}},{"type":"orthographic"}],)"
            R"("extensions":{"KHR_lights_punctual":{"lights":[{"type":"directional"},{"type":"point","color":[1,0.5,0],"intensity":20,"range":8},)"
            R"({"type":"spot","spot":{"innerConeAngle":0.2,"outerConeAngle":0.5}},{"type":"area"}]}},)"
            R"("skins":[{}],"animations":[{}],"nodes":[{"name":"Eye","camera":0},{"name":"Top","camera":1},)"
            R"({"name":"Sun","extensions":{"KHR_lights_punctual":{"light":0}}},{"name":"Lamp","extensions":{"KHR_lights_punctual":{"light":1}}},)"
            R"({"name":"Torch","extensions":{"KHR_lights_punctual":{"light":2}}},{"name":"Panel","extensions":{"KHR_lights_punctual":{"light":3}}}]})");
    }

}  // namespace BECore::Fuzz
