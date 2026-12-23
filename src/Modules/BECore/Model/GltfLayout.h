#pragma once

#include <BECore/Math/Vec3.h>
#include <BECore/Model/ModelData.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <numbers>

namespace BECore {

    /// The most nodes a layout file may hold: each becomes a node of a scene
    inline constexpr size_t kMaxLayoutNodes = 8192;

    /// A perspective camera of a layout
    struct LayoutCamera {
        float fovYDegrees = 0.0f;  ///< inside 0 to 180
        float nearPlane = 0.0f;    ///< above 0
        Optional<float> farPlane;  ///< beyond nearPlane; none when the file leaves it open
    };

    CORE_ENUM(LayoutLightType, uint8_t, Directional, Point, Spot)

    /// A light of `KHR_lights_punctual`, its numbers as the file gives them
    struct LayoutLight {
        LayoutLightType type = LayoutLightType::Directional;
        Vec3 color{1.0f, 1.0f, 1.0f};  ///< linear, not sRGB, from 0
        float intensity = 1.0f;        ///< from 0, not converted
        Optional<float> range;         ///< above 0
        // Half angles of a spot, in radians: 0 <= inner <= outer, and outer above 0 and at most pi / 2
        float innerConeAngle = 0.0f;
        float outerConeAngle = std::numbers::pi_v<float> / 4.0f;
    };

    struct LayoutNode {
        String name;                ///< not empty, unique in the layout, no control character
        Optional<uint32_t> parent;  ///< into LayoutData::nodes, always before this node
        ModelTransform transform;   ///< local
        Optional<String> model;     ///< the text `extras.model`, as the file gives it
        bool hasMesh = false;
        Optional<LayoutCamera> camera;
        Optional<LayoutLight> light;
    };

    /// What of the file is not read, though the rest of it is
    struct LayoutSkip {
        String node;  ///< the name of the node; empty for what belongs to the whole file
        String reason;
    };

    struct LayoutData {
        Vector<LayoutNode> nodes;  ///< of the default scene, every parent before its children
        Vector<LayoutSkip> skipped;
    };

    /**
     * @brief Reads the placement of the nodes, the cameras and the lights of a binary glTF 2.0 file, or says why it cannot (`Model/CLAUDE.md`,
     * "Layouts").
     *
     * Safe on any bytes, like ImportGlb(). Pure: no file, no service, and nothing is interned, since the names are the file's and the pool never frees.
     */
    [[nodiscard]] std::expected<LayoutData, String> ReadGlbLayout(Span<const uint8_t> bytes);

}  // namespace BECore
