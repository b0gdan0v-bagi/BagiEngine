#include "ModelImpostor.h"

#include <BECore/Math/Aabb.h>
#include <BECore/Model/ModelPose.h>
#include <BECore/Renderer/Render3D/Renderer3DConstants.h>
#include <cmath>

namespace BECore {

    namespace {

        /// Samples along each side of a texel: the share of them that is covered is its alpha
        constexpr uint32_t kSamplesPerSide = 2;
        constexpr uint32_t kSamplesPerTexel = kSamplesPerSide * kSamplesPerSide;
        /// Empty texels around each view, so that filtering at the edge of one plane takes nothing of the other
        constexpr uint32_t kMargin = 2;
        /// The most texels of a view that the box spans
        constexpr float kContentSide = static_cast<float>(kImpostorViewSide - 2 * kMargin);
        /// A see-through material is in the picture where it is at least this opaque
        constexpr float kBlendCutoff = 0.5f;
        /// How far the normals of the card lean from the face of its plane toward +Y, so that a high sun lights it as a crown and not as a wall
        constexpr float kNormalLift = 0.5f;
        constexpr size_t kBytesPerTexel = 4;
        constexpr float kByteMax = 255.0f;

        /// How a material colours a triangle
        struct Surface {
            Vec4 factor;
            const PixelBuffer* image = nullptr;  // null: white
            TextureWrapping wrap;                // of `image`
            float cutoff = 0.0f;                 // a sample below it is not there
        };

        /// A primitive of a node that shows
        struct Piece {
            const MeshData* mesh = nullptr;
            Mat4 world;  // of its node, at rest
            Surface surface;
        };

        /// A corner of a triangle in the space of the model
        struct Corner {
            Vec3 position;
            Vec2 uv;
        };

        /// The sides of a view along -Z, whose right is +X, and of one along -X, whose right is -Z
        CORE_ENUM(ViewAxis, uint8_t, Z, X)

        /// Where the parts of the picture lie: the model's box in texels of each view
        struct Layout {
            Aabb box;
            float scale = 0.0f;  // texels per unit of the model
            uint32_t height = 0;
            uint32_t frontWidth = 0;
            uint32_t sideWidth = 0;

            [[nodiscard]] uint32_t WidthOf(ViewAxis axis) const {
                return axis == ViewAxis::Z ? frontWidth : sideWidth;
            }

            /// The texel of the view of @p axis that @p point falls on, and in z how near it is: more is nearer
            [[nodiscard]] Vec3 Project(ViewAxis axis, const Vec3& point) const {
                const float across = axis == ViewAxis::Z ? point.x - box.min.x : box.max.z - point.z;
                return {static_cast<float>(kMargin) + across * scale, static_cast<float>(kMargin) + (box.max.y - point.y) * scale, axis == ViewAxis::Z ? point.z : point.x};
            }
        };

        /// The samples of one view: linear colour and depth
        struct View {
            View(uint32_t width, uint32_t height)
                : width(width * kSamplesPerSide), height(height * kSamplesPerSide), colors(static_cast<size_t>(this->width) * this->height),
                  depths(colors.size(), -std::numeric_limits<float>::infinity()) {}

            uint32_t width = 0;  // in samples
            uint32_t height = 0;
            Vector<Vec3> colors;
            Vector<float> depths;  // -infinity: nothing is there
        };

        /// The samples whose centres a triangle may cover, both ends included; none when a last one is before its first
        struct SampleRange {
            int64_t firstColumn = 0;
            int64_t lastColumn = -1;
            int64_t firstRow = 0;
            int64_t lastRow = -1;

            [[nodiscard]] uint64_t Count() const {
                return lastColumn < firstColumn || lastRow < firstRow ? 0 : static_cast<uint64_t>(lastColumn - firstColumn + 1) * static_cast<uint64_t>(lastRow - firstRow + 1);
            }
        };

        bool IsFinite(const Vec3& value) {
            return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z);
        }

        Surface SurfaceOf(const ModelData& model, const ModelPrimitive& primitive, Span<const PixelBuffer> images) {
            const ModelMaterial material = primitive.material ? model.materials[*primitive.material] : ModelMaterial{};
            Surface surface{.factor = material.baseColorFactor};
            if (material.alphaMode == ModelAlphaMode::Mask) {
                surface.cutoff = material.alphaCutoff;
            } else if (material.alphaMode == ModelAlphaMode::Blend) {
                surface.cutoff = kBlendCutoff;
            }
            if (material.baseColorImage && *material.baseColorImage < images.size()) {
                const PixelBuffer& image = images[*material.baseColorImage];
                if (image.width != 0 && image.height != 0 && image.rgba.size() >= static_cast<size_t>(image.width) * image.height * kBytesPerTexel) {
                    surface.image = &image;
                    surface.wrap = material.wraps.baseColor;
                }
            }
            return surface;
        }

        Vector<Piece> GatherPieces(const ModelData& model, Span<const PixelBuffer> images) {
            ModelPose pose;
            ResetToRest(model, pose);
            Vector<Mat4> world;
            ComputeWorldMatrices(model, pose, world);
            Vector<Piece> pieces;
            for (size_t i = 0; i < model.nodes.size(); ++i) {
                const ModelNode& node = model.nodes[i];
                // A collision part has no `mesh`
                if (!node.mesh || node.isLowerLevel) {
                    continue;
                }
                for (const ModelPrimitive& primitive : model.meshes[*node.mesh].primitives) {
                    const bool isSkinned = node.skin && !primitive.influences.empty();
                    if (!isSkinned && !primitive.mesh.indices.empty()) {
                        pieces.push_back({&primitive.mesh, world[i], SurfaceOf(model, primitive, images)});
                    }
                }
            }
            return pieces;
        }

        /// Calls @p visit with the three corners of every triangle of @p pieces and its surface; @p corners is scratch
        template <typename TVisit>
        void ForEachTriangle(const Vector<Piece>& pieces, Vector<Corner>& corners, TVisit visit) {
            for (const Piece& piece : pieces) {
                const MeshData& mesh = *piece.mesh;
                corners.clear();
                for (const Vertex3D& vertex : mesh.vertices) {
                    corners.push_back({piece.world.TransformPoint(vertex.position), vertex.uv});
                }
                for (size_t first = 0; first + 2 < mesh.indices.size(); first += 3) {
                    visit(corners[mesh.indices[first]], corners[mesh.indices[first + 1]], corners[mesh.indices[first + 2]], piece.surface);
                }
            }
        }

        /// The samples of a view of @p width by @p height texels that the box of the three projected corners reaches
        SampleRange RangeOf(const Array<Vec3, 3>& points, uint32_t width, uint32_t height) {
            // The sample of index i has its centre at i + 0.5
            const auto range = [](float a, float b, float c, uint32_t samples, int64_t& first, int64_t& last) {
                const float limit = static_cast<float>(samples);
                const float low = std::clamp(std::min({a, b, c}) * kSamplesPerSide - 0.5f, -1.0f, limit);
                const float high = std::clamp(std::max({a, b, c}) * kSamplesPerSide - 0.5f, -1.0f, limit);
                first = std::max<int64_t>(0, static_cast<int64_t>(std::ceil(low)));
                last = std::min<int64_t>(static_cast<int64_t>(samples) - 1, static_cast<int64_t>(std::floor(high)));
            };
            SampleRange samples;
            range(points[0].x, points[1].x, points[2].x, width * kSamplesPerSide, samples.firstColumn, samples.lastColumn);
            range(points[0].y, points[1].y, points[2].y, height * kSamplesPerSide, samples.firstRow, samples.lastRow);
            return samples;
        }

        /// @p coordinate brought into 0 to 1 as a sampler of the mode @p wrap reads it
        float WrapCoordinate(float coordinate, TextureWrap wrap) {
            if (wrap == TextureWrap::Repeat) {
                coordinate -= std::floor(coordinate);
            } else if (wrap == TextureWrap::Mirror) {
                coordinate = std::abs(coordinate - 2.0f * std::round(coordinate * 0.5f));
            }
            // Not std::clamp: the blend of huge coordinates can be infinite, and the NaN of its fraction must not reach a cast to an index
            return coordinate > 0.0f ? std::min(coordinate, 1.0f) : 0.0f;
        }

        /// Draws one triangle, from either side: the card shows one picture to both
        void Rasterize(View& view, const SampleRange& range, Array<Vec3, 3> points, Array<Vec2, 3> uvs, const Surface& surface, const Array<float, kSrgbByteValues>& linear) {
            for (Vec3& point : points) {
                point.x *= kSamplesPerSide;
                point.y *= kSamplesPerSide;
            }
            const auto edge = [](const Vec3& from, const Vec3& to, float x, float y) { return (to.x - from.x) * (y - from.y) - (to.y - from.y) * (x - from.x); };
            float area = edge(points[0], points[1], points[2].x, points[2].y);
            if (area < 0.0f) {
                std::swap(points[1], points[2]);
                std::swap(uvs[1], uvs[2]);
                area = -area;
            }
            if (!(area > 0.0f)) {
                return;
            }
            for (int64_t row = range.firstRow; row <= range.lastRow; ++row) {
                const float y = static_cast<float>(row) + 0.5f;
                for (int64_t column = range.firstColumn; column <= range.lastColumn; ++column) {
                    const float x = static_cast<float>(column) + 0.5f;
                    // Edges included, so that two triangles that share one leave no sample between them
                    const float first = edge(points[1], points[2], x, y);
                    const float second = edge(points[2], points[0], x, y);
                    const float third = edge(points[0], points[1], x, y);
                    if (first < 0.0f || second < 0.0f || third < 0.0f) {
                        continue;
                    }
                    const Array<float, 3> weights{first / area, second / area, third / area};
                    const float depth = weights[0] * points[0].z + weights[1] * points[1].z + weights[2] * points[2].z;
                    const size_t index = static_cast<size_t>(row) * view.width + static_cast<size_t>(column);
                    if (!(depth > view.depths[index])) {
                        continue;
                    }
                    Vec3 color{surface.factor.x, surface.factor.y, surface.factor.z};
                    float alpha = surface.factor.w;
                    if (surface.image != nullptr) {
                        const auto texelOf = [](float coordinate, TextureWrap wrap, uint32_t side) {
                            return std::min(static_cast<uint32_t>(WrapCoordinate(coordinate, wrap) * static_cast<float>(side)), side - 1);
                        };
                        const float u = weights[0] * uvs[0].x + weights[1] * uvs[1].x + weights[2] * uvs[2].x;
                        const float v = weights[0] * uvs[0].y + weights[1] * uvs[1].y + weights[2] * uvs[2].y;
                        const uint32_t texelRow = texelOf(v, surface.wrap.v, surface.image->height);
                        const uint32_t texelColumn = texelOf(u, surface.wrap.u, surface.image->width);
                        const uint8_t* const texel = surface.image->rgba.data() + (static_cast<size_t>(texelRow) * surface.image->width + texelColumn) * kBytesPerTexel;
                        color = {color.x * linear[texel[0]], color.y * linear[texel[1]], color.z * linear[texel[2]]};
                        alpha *= static_cast<float>(texel[3]) / kByteMax;
                    }
                    if (alpha < surface.cutoff) {
                        continue;
                    }
                    view.depths[index] = depth;
                    view.colors[index] = color;
                }
            }
        }

        /// Writes @p view into @p picture from the column @p left; answers whether anything of it shows
        bool Resolve(const View& view, uint32_t left, PixelBuffer& picture) {
            const uint32_t width = view.width / kSamplesPerSide;
            const uint32_t height = view.height / kSamplesPerSide;
            Vector<Vec3> colors(static_cast<size_t>(width) * height);
            Vector<uint32_t> covered(colors.size(), 0);
            bool shows = false;
            for (uint32_t row = 0; row < view.height; ++row) {
                for (uint32_t column = 0; column < view.width; ++column) {
                    const size_t sample = static_cast<size_t>(row) * view.width + column;
                    if (view.depths[sample] == -std::numeric_limits<float>::infinity()) {
                        continue;
                    }
                    const size_t texel = static_cast<size_t>(row / kSamplesPerSide) * width + column / kSamplesPerSide;
                    colors[texel] = colors[texel] + view.colors[sample];
                    ++covered[texel];
                    shows = true;
                }
            }
            for (size_t texel = 0; texel < colors.size(); ++texel) {
                if (covered[texel] != 0) {
                    colors[texel] = colors[texel] * (1.0f / static_cast<float>(covered[texel]));
                }
            }
            for (uint32_t row = 0; row < height; ++row) {
                for (uint32_t column = 0; column < width; ++column) {
                    const size_t texel = static_cast<size_t>(row) * width + column;
                    Vec3 color = colors[texel];
                    // An empty texel takes the colour of what is beside it, so that filtering straight alpha makes no dark fringe
                    if (covered[texel] == 0) {
                        uint32_t neighbours = 0;
                        for (uint32_t y = row == 0 ? 0 : row - 1; y <= std::min(row + 1, height - 1); ++y) {
                            for (uint32_t x = column == 0 ? 0 : column - 1; x <= std::min(column + 1, width - 1); ++x) {
                                const size_t beside = static_cast<size_t>(y) * width + x;
                                if (covered[beside] != 0) {
                                    color = color + colors[beside];
                                    ++neighbours;
                                }
                            }
                        }
                        if (neighbours != 0) {
                            color = color * (1.0f / static_cast<float>(neighbours));
                        }
                    }
                    uint8_t* const out = picture.rgba.data() + (static_cast<size_t>(row) * picture.width + left + column) * kBytesPerTexel;
                    out[0] = LinearToSrgb(color.x);
                    out[1] = LinearToSrgb(color.y);
                    out[2] = LinearToSrgb(color.z);
                    out[3] = static_cast<uint8_t>((covered[texel] * static_cast<uint32_t>(kByteMax) + kSamplesPerTexel / 2) / kSamplesPerTexel);
                }
            }
            return shows;
        }

        MeshData MakeCard(const Layout& layout) {
            const Aabb& box = layout.box;
            const Vec3 middle = (box.min + box.max) * 0.5f;
            const float width = static_cast<float>(layout.frontWidth + layout.sideWidth);
            MeshData card;
            // A quad facing @p face, its corners from the bottom left as it is seen, counter-clockwise
            const auto addQuad = [&](ViewAxis axis, const Vec3& left, const Vec3& right, const Vec3& face) {
                const Vec3 normal = (face * (1.0f - kNormalLift) + Vec3{0.0f, kNormalLift, 0.0f}).Normalized();
                const uint32_t first = static_cast<uint32_t>(card.vertices.size());
                const float start = axis == ViewAxis::Z ? 0.0f : static_cast<float>(layout.frontWidth);
                const auto add = [&](const Vec3& foot, float height) {
                    const Vec3 position{foot.x, height, foot.z};
                    const Vec3 texel = layout.Project(axis, position);
                    card.vertices.push_back({position, normal, {(start + texel.x) / width, texel.y / static_cast<float>(layout.height)}});
                };
                add(left, box.min.y);
                add(right, box.min.y);
                add(right, box.max.y);
                add(left, box.max.y);
                for (const uint32_t corner : {0u, 1u, 2u, 0u, 2u, 3u}) {
                    card.indices.push_back(first + corner);
                }
            };
            const Vec3 minX{box.min.x, 0.0f, middle.z};
            const Vec3 maxX{box.max.x, 0.0f, middle.z};
            const Vec3 minZ{middle.x, 0.0f, box.min.z};
            const Vec3 maxZ{middle.x, 0.0f, box.max.z};
            addQuad(ViewAxis::Z, minX, maxX, {0.0f, 0.0f, 1.0f});
            addQuad(ViewAxis::Z, maxX, minX, {0.0f, 0.0f, -1.0f});
            addQuad(ViewAxis::X, maxZ, minZ, {1.0f, 0.0f, 0.0f});
            addQuad(ViewAxis::X, minZ, maxZ, {-1.0f, 0.0f, 0.0f});
            return card;
        }

    }  // namespace

    std::expected<ModelImpostor, String> BakeModelImpostor(const ModelData& model, Span<const PixelBuffer> images) {
        const Vector<Piece> pieces = GatherPieces(model, images);
        const String tooMuch = "the model asks for more work than a flat picture is given";
        uint64_t work = 0;
        for (const Piece& piece : pieces) {
            // Before any is transformed: many nodes may name one large mesh
            work += piece.mesh->vertices.size() + piece.mesh->indices.size() / 3;
        }
        if (work > kMaxImpostorSampleTests) {
            return std::unexpected(tooMuch);
        }

        Vector<Corner> corners;
        Optional<Aabb> around;
        bool isFinite = true;
        ForEachTriangle(pieces, corners, [&](const Corner& a, const Corner& b, const Corner& c, const Surface&) {
            for (const Corner* const corner : {&a, &b, &c}) {
                isFinite = isFinite && IsFinite(corner->position) && std::isfinite(corner->uv.x) && std::isfinite(corner->uv.y);
                if (around) {
                    around->Extend(corner->position);
                } else {
                    around = Aabb{corner->position, corner->position};
                }
            }
        });
        for (const Piece& piece : pieces) {
            const Vec4& factor = piece.surface.factor;
            isFinite = isFinite && std::isfinite(factor.x) && std::isfinite(factor.y) && std::isfinite(factor.z) && std::isfinite(factor.w);
        }
        if (!around) {
            return std::unexpected("the model has nothing that a flat picture can show");
        }
        const Vec3 size = around->max - around->min;
        if (!isFinite || !IsFinite(size)) {
            return std::unexpected("the model has a value that is not a number");
        }
        if (!(size.y > 0.0f) || !(std::max(size.x, size.z) > 0.0f)) {
            return std::unexpected("the model's box has no height or no width");
        }

        Layout layout{.box = *around, .scale = kContentSide / std::max({size.x, size.y, size.z})};
        if (!std::isfinite(layout.scale)) {
            return std::unexpected("the model is too small for a flat picture");
        }
        const auto texels = [&layout](float length) {
            // The rounding of the scale may pass the side by a fraction of a texel
            return static_cast<uint32_t>(std::min(std::ceil(length * layout.scale), kContentSide)) + 2 * kMargin;
        };
        layout.height = texels(size.y);
        layout.frontWidth = texels(size.x);
        layout.sideWidth = texels(size.z);

        const auto project = [&layout](ViewAxis axis, const Corner& a, const Corner& b, const Corner& c) {
            return Array<Vec3, 3>{layout.Project(axis, a.position), layout.Project(axis, b.position), layout.Project(axis, c.position)};
        };
        constexpr Array<ViewAxis, 2> kAxes{ViewAxis::Z, ViewAxis::X};
        // Counted before anything is drawn, so that a refused model costs no more than the count
        ForEachTriangle(pieces, corners, [&](const Corner& a, const Corner& b, const Corner& c, const Surface&) {
            for (const ViewAxis axis : kAxes) {
                work += RangeOf(project(axis, a, b, c), layout.WidthOf(axis), layout.height).Count();
            }
        });
        if (work > kMaxImpostorSampleTests) {
            return std::unexpected(tooMuch);
        }

        const Array<float, kSrgbByteValues> linear = MakeSrgbToLinearTable();
        ModelImpostor impostor;
        PixelBuffer& picture = impostor.picture;
        picture.width = layout.frontWidth + layout.sideWidth;
        picture.height = layout.height;
        picture.rgba.resize(static_cast<size_t>(picture.width) * picture.height * kBytesPerTexel);
        bool shows = false;
        uint32_t left = 0;
        for (const ViewAxis axis : kAxes) {
            View view(layout.WidthOf(axis), layout.height);
            ForEachTriangle(pieces, corners, [&](const Corner& a, const Corner& b, const Corner& c, const Surface& surface) {
                const Array<Vec3, 3> points = project(axis, a, b, c);
                Rasterize(view, RangeOf(points, layout.WidthOf(axis), layout.height), points, {a.uv, b.uv, c.uv}, surface, linear);
            });
            shows = Resolve(view, left, picture) || shows;
            left += layout.WidthOf(axis);
        }
        if (!shows) {
            return std::unexpected("nothing of the model shows in a flat picture");
        }
        impostor.card = MakeCard(layout);
        return impostor;
    }

}  // namespace BECore
