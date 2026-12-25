#pragma once

#include <BECore/File/Path.h>
#include <BECore/Format/Format.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/SceneNode.h>
#include <Common/Require.h>
#include <Common/TestFiles.h>
#include <bit>
#include <cstdint>

// The lines of a determinism reference file and of the run that is compared with it: floats by their bits, so equal text is equal numbers

namespace BECore::Tests {

    /// The lines of the file @p path without its comments and empty lines
    inline String ReadLinesWithoutComments(const Path& path) {
        const String text = ReadFile(path);
        String lines;
        StringView rest = text;
        while (!rest.empty()) {
            const size_t end = rest.find('\n');
            const StringView line = rest.substr(0, end);
            rest.remove_prefix(end == StringView::npos ? rest.size() : end + 1);
            if (!line.empty() && line.front() != '#') {
                lines.append(line.data(), line.size());
                lines.push_back('\n');
            }
        }
        return lines;
    }

    /// The line of a 2D body: the name of @p node, the bits of its position and of its turn about Z
    inline void AppendBodyLine2D(const SceneNode& node, String& lines) {
        const TransformComponent& transform = Require(node.GetComponent<TransformComponent>());
        const Vec2 position = transform.GetPosition2D();
        const Quat& rotation = transform.GetRotation();
        lines += Format("{} {:08x} {:08x} {:08x} {:08x}\n", node.GetName().CStr(), std::bit_cast<uint32_t>(position.x), std::bit_cast<uint32_t>(position.y), std::bit_cast<uint32_t>(rotation.z),
                        std::bit_cast<uint32_t>(rotation.w));
    }

    /// The line of a 3D body: the name of @p node, the bits of its position and of its rotation
    inline void AppendBodyLine3D(const SceneNode& node, String& lines) {
        const TransformComponent& transform = Require(node.GetComponent<TransformComponent>());
        const Vec3 position = transform.GetPosition();
        const Quat& rotation = transform.GetRotation();
        lines += Format("{} {:08x} {:08x} {:08x} {:08x} {:08x} {:08x} {:08x}\n", node.GetName().CStr(), std::bit_cast<uint32_t>(position.x), std::bit_cast<uint32_t>(position.y),
                        std::bit_cast<uint32_t>(position.z), std::bit_cast<uint32_t>(rotation.x), std::bit_cast<uint32_t>(rotation.y), std::bit_cast<uint32_t>(rotation.z),
                        std::bit_cast<uint32_t>(rotation.w));
    }

}  // namespace BECore::Tests
