#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/PoolString/StaticPoolString.h>

namespace BECore {
    class Scene;
}

namespace BECore::Stress {

    struct StressSettings;

    struct StressViewNames {
        /// The colour table of `--stress-post=lut`, a strip of tools/stress/assets/make_stress_lut.py
        static constexpr auto gradeLut = "assets/textures/stress_grade_lut.png"_intern;
    };

    /**
     * @brief Applies `--stress-no-shadow`, `--stress-no-culling`, `--stress-post` and `--stress-ao` (StressPost.h) to a 3D stress scene whose camera
     * and light are the scene file's.
     *
     * The lights on the root's children lose their shadow, the 3D passes draw what is out of view too, the cameras on the root's children get the
     * steps and the occlusion, and the 3D system gets the view. Without a flag the scene keeps what its file says. For the first update of the
     * scene's component: the 3D system that culling and the view are set on is there when the scene file has a camera.
     *
     * @param gradeLut the file the camera's colour table is read from
     */
    void ApplyStressViewFlags(Scene& scene, const StressSettings& settings, PoolString gradeLut);

}  // namespace BECore::Stress
