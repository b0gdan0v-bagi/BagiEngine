#include <BECore/Model/GltfLayout.h>
#include <Fuzz/FuzzChecks.h>
#include <Fuzz/FuzzTargets.h>
#include <cmath>
#include <cstring>

namespace BECore::Fuzz {

    namespace {

        constexpr float kUnitTolerance = 1e-4f;

        void CheckFinite(const Vec3& value) {
            FUZZ_CHECK(std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z));
        }

        void CheckNode(const LayoutNode& node) {
            CheckFinite(node.transform.translation);
            CheckFinite(node.transform.scale);
            const Quat& turn = node.transform.rotation;
            FUZZ_CHECK(std::abs(turn.x * turn.x + turn.y * turn.y + turn.z * turn.z + turn.w * turn.w - 1.0f) <= kUnitTolerance);
            if (node.camera) {
                FUZZ_CHECK(node.camera->fovYDegrees > 0.0f && node.camera->fovYDegrees < 180.0f);
                FUZZ_CHECK(node.camera->nearPlane > 0.0f && std::isfinite(node.camera->nearPlane));
                FUZZ_CHECK(!node.camera->farPlane || (*node.camera->farPlane > node.camera->nearPlane && std::isfinite(*node.camera->farPlane)));
            }
            if (node.light) {
                CheckFinite(node.light->color);
                FUZZ_CHECK(node.light->color.x >= 0.0f && node.light->color.y >= 0.0f && node.light->color.z >= 0.0f);
                FUZZ_CHECK(node.light->intensity >= 0.0f && std::isfinite(node.light->intensity));
                FUZZ_CHECK(!node.light->range || (*node.light->range > 0.0f && std::isfinite(*node.light->range)));
                FUZZ_CHECK(node.light->innerConeAngle >= 0.0f && node.light->innerConeAngle <= node.light->outerConeAngle);
                FUZZ_CHECK(node.light->outerConeAngle > 0.0f && std::isfinite(node.light->outerConeAngle));
            }
        }

        void CheckLayout(const LayoutData& layout) {
            FUZZ_CHECK(layout.nodes.size() <= kMaxLayoutNodes);
            HashSet<String> names;
            for (size_t i = 0; i < layout.nodes.size(); ++i) {
                const LayoutNode& node = layout.nodes[i];
                FUZZ_CHECK(!node.parent || *node.parent < i);
                FUZZ_CHECK(!node.name.empty() && !HasControlCharacter(node.name));
                FUZZ_CHECK(names.insert(node.name).second);
                CheckNode(node);
            }
            for (const LayoutSkip& skip : layout.skipped) {
                FUZZ_CHECK(!skip.reason.empty());
            }
        }

        /// Everything the layout holds, field by field: structs have padding
        uint64_t DigestLayout(const LayoutData& layout) {
            FuzzDigest digest;
            digest.Add(layout.nodes.size());
            for (const LayoutNode& node : layout.nodes) {
                digest.AddText(node.name);
                digest.Add(node.parent.value_or(layout.nodes.size()));
                digest.Add(node.transform.translation);
                digest.Add(node.transform.rotation);
                digest.Add(node.transform.scale);
                digest.Add(node.model.has_value());
                digest.AddText(node.model ? StringView(*node.model) : StringView());
                digest.Add(node.hasMesh);
                digest.Add(node.camera.has_value());
                if (node.camera) {
                    digest.Add(node.camera->fovYDegrees);
                    digest.Add(node.camera->nearPlane);
                    digest.Add(node.camera->farPlane.value_or(0.0f));
                }
                digest.Add(node.light.has_value());
                if (node.light) {
                    digest.Add(node.light->type);
                    digest.Add(node.light->color);
                    digest.Add(node.light->intensity);
                    digest.Add(node.light->range.value_or(0.0f));
                    digest.Add(node.light->innerConeAngle);
                    digest.Add(node.light->outerConeAngle);
                }
            }
            for (const LayoutSkip& skip : layout.skipped) {
                digest.AddText(skip.node);
                digest.AddText(skip.reason);
            }
            return digest.Value();
        }

    }  // namespace

    void FuzzGltfLayout(const uint8_t* data, size_t size) {
        // The second read is of a copy one byte into its buffer: a file in memory need not be aligned
        Vector<uint8_t> shifted(size + 1, 0);
        if (size != 0) {
            std::memcpy(shifted.data() + 1, data, size);
        }
        const std::expected<LayoutData, String> first = ReadGlbLayout({data, size});
        const std::expected<LayoutData, String> second = ReadGlbLayout({shifted.data() + 1, size});
        FUZZ_CHECK(first.has_value() == second.has_value());
        if (!first) {
            // One bounded line: it goes to the caller's answer
            FUZZ_CHECK(!first.error().empty() && first.error().size() <= kMaxRefusalBytes);
            FUZZ_CHECK(!HasControlCharacter(first.error()));
            FUZZ_CHECK(first.error() == second.error());
            return;
        }
        CheckLayout(*first);
        FUZZ_CHECK(DigestLayout(*first) == DigestLayout(*second));
    }

}  // namespace BECore::Fuzz
