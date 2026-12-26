#include "ModelCardThin.h"

#include <BECore/Math/Vec3d.h>
#include <EASTL/algorithm.h>
#include <EASTL/sort.h>
#include <cmath>

namespace BECore {

    namespace {

        constexpr uint32_t kCorners = 3;
        /// The cells of the space-filling key along the largest side of the cards' middles
        constexpr uint32_t kKeyBits = 10;
        /// A closed piece whose volume is below this share of the cube of its area's square root encloses nothing: a front and back face
        constexpr double kEmptyVolume = 1e-6;

        constexpr uint32_t kNone = std::numeric_limits<uint32_t>::max();

        struct Piece {
            Vector<uint32_t> triangles;  ///< in the order of the mesh
            double area = 0.0;
            Vec3d middle;
            bool isKept = false;
        };

        /// The bits of @p value with two empty places after each
        uint32_t Spread(uint32_t value) {
            uint32_t result = 0;
            for (uint32_t bit = 0; bit < kKeyBits; ++bit) {
                result |= ((value >> bit) & 1u) << (kCorners * bit);
            }
            return result;
        }

        /// The connected pieces of @p triangles, in the order of their first triangle
        Vector<Piece> SplitPieces(const ModelTriangles& triangles) {
            Vector<uint32_t> parents(triangles.placeCount);
            for (uint32_t place = 0; place < triangles.placeCount; ++place) {
                parents[place] = place;
            }
            const auto rootOf = [&parents](uint32_t place) {
                while (parents[place] != place) {
                    parents[place] = parents[parents[place]];
                    place = parents[place];
                }
                return place;
            };
            const size_t count = triangles.corners.size() / kCorners;
            for (size_t first = 0; first < count * kCorners; first += kCorners) {
                const uint32_t root = rootOf(triangles.places[triangles.corners[first]]);
                parents[rootOf(triangles.places[triangles.corners[first + 1]])] = root;
                parents[rootOf(triangles.places[triangles.corners[first + 2]])] = root;
            }

            Vector<Piece> pieces;
            Vector<uint32_t> pieceOf(triangles.placeCount, kNone);
            for (uint32_t triangle = 0; triangle < count; ++triangle) {
                const uint32_t root = rootOf(triangles.places[triangles.corners[triangle * kCorners]]);
                if (pieceOf[root] == kNone) {
                    pieceOf[root] = static_cast<uint32_t>(pieces.size());
                    pieces.emplace_back();
                }
                pieces[pieceOf[root]].triangles.push_back(triangle);
            }
            return pieces;
        }

        /// Whether some edge of the measured @p piece has a triangle on one side alone, or its faces enclose no volume
        bool IsOpenOrEmpty(const Piece& piece, const ModelMeshView& mesh, const ModelTriangles& triangles) {
            Vector<uint64_t> edges;
            edges.reserve(piece.triangles.size() * kCorners);
            double sixVolumes = 0.0;
            for (const uint32_t triangle : piece.triangles) {
                const uint32_t* corners = triangles.corners.data() + triangle * kCorners;
                for (uint32_t i = 0; i < kCorners; ++i) {
                    const uint32_t from = triangles.places[corners[i]];
                    const uint32_t to = triangles.places[corners[(i + 1) % kCorners]];
                    edges.push_back((static_cast<uint64_t>(eastl::min(from, to)) << 32) | eastl::max(from, to));
                }
                const Vec3d a = Vec3d{mesh.positions[corners[0]]} - piece.middle;
                const Vec3d b = Vec3d{mesh.positions[corners[1]]} - piece.middle;
                const Vec3d c = Vec3d{mesh.positions[corners[2]]} - piece.middle;
                sixVolumes += Dot(a, Cross(b, c));
            }
            if (std::abs(sixVolumes) / 6.0 <= kEmptyVolume * piece.area * std::sqrt(piece.area)) {
                return true;
            }
            eastl::sort(edges.begin(), edges.end());
            for (size_t i = 0; i < edges.size(); ++i) {
                if ((i == 0 || edges[i - 1] != edges[i]) && (i + 1 == edges.size() || edges[i + 1] != edges[i])) {
                    return true;
                }
            }
            return false;
        }

        void Measure(Piece& piece, const ModelMeshView& mesh, const ModelTriangles& triangles) {
            Vec3d weighted;
            for (const uint32_t triangle : piece.triangles) {
                const uint32_t* corners = triangles.corners.data() + triangle * kCorners;
                const Vec3d a{mesh.positions[corners[0]]};
                const Vec3d b{mesh.positions[corners[1]]};
                const Vec3d c{mesh.positions[corners[2]]};
                const double area = Cross(b - a, c - a).Length() * 0.5;
                piece.area += area;
                weighted = weighted + (a + b + c) * (area / 3.0);
            }
            piece.middle = weighted / piece.area;
        }

        /// Marks the cards to keep: about @p ratio of their triangles, taken along a curve that visits near places together, so that the
        /// kept ones are spread like all of them
        void ChooseCards(Vector<Piece>& pieces, Span<const uint32_t> cards, double ratio) {
            Vec3d low = pieces[cards[0]].middle;
            Vec3d high = low;
            for (const uint32_t card : cards) {
                const Vec3d& middle = pieces[card].middle;
                low = {eastl::min(low.x, middle.x), eastl::min(low.y, middle.y), eastl::min(low.z, middle.z)};
                high = {eastl::max(high.x, middle.x), eastl::max(high.y, middle.y), eastl::max(high.z, middle.z)};
            }
            const Vec3d size = high - low;
            const double largest = eastl::max(size.x, eastl::max(size.y, size.z));
            const double perUnit = largest > 0.0 ? static_cast<double>((1u << kKeyBits) - 1) / largest : 0.0;

            Vector<Pair<uint32_t, uint32_t>> order;  // key, piece
            order.reserve(cards.size());
            for (const uint32_t card : cards) {
                const Vec3d cell = (pieces[card].middle - low) * perUnit;
                const uint32_t key = Spread(static_cast<uint32_t>(cell.x)) | (Spread(static_cast<uint32_t>(cell.y)) << 1) | (Spread(static_cast<uint32_t>(cell.z)) << 2);
                order.push_back(MakePair(key, card));
            }
            eastl::sort(order.begin(), order.end(), [](const Pair<uint32_t, uint32_t>& a, const Pair<uint32_t, uint32_t>& b) { return a.first != b.first ? a.first < b.first : a.second < b.second; });

            // What the ratio owes so far: a card is taken as soon as at least half of it is owed
            double owed = 0.0;
            bool isAnyKept = false;
            for (const auto& [key, card] : order) {
                Piece& piece = pieces[card];
                const double triangles = static_cast<double>(piece.triangles.size());
                owed += ratio * triangles;
                if (owed >= 0.5 * triangles) {
                    owed -= triangles;
                    piece.isKept = true;
                    isAnyKept = true;
                }
            }
            if (!isAnyKept) {
                pieces[order.front().second].isKept = true;
            }
        }

        void AppendTriangles(const Piece& piece, const ModelTriangles& triangles, Vector<uint32_t>& indices) {
            for (const uint32_t triangle : piece.triangles) {
                const uint32_t* corners = triangles.corners.data() + triangle * kCorners;
                indices.insert(indices.end(), corners, corners + kCorners);
            }
        }

    }  // namespace

    ModelCards ModelCardsOf(const ModelMaterial& material) {
        if (material.alphaMode != ModelAlphaMode::Opaque) {
            return ModelCards::CutOut;
        }
        return material.doubleSided ? ModelCards::TwoSided : ModelCards::None;
    }

    ModelReducedMesh CompactModelMesh(const ModelMeshView& mesh, Span<const uint32_t> indices) {
        Vector<uint32_t> renamed(mesh.positions.size(), kNone);
        for (const uint32_t index : indices) {
            renamed[index] = 0;
        }
        ModelReducedMesh result;
        for (uint32_t vertex = 0; vertex < renamed.size(); ++vertex) {
            if (renamed[vertex] != kNone) {
                renamed[vertex] = static_cast<uint32_t>(result.vertices.size());
                result.vertices.push_back(vertex);
                result.positions.push_back(mesh.positions[vertex]);
            }
        }
        result.indices.reserve(indices.size());
        for (const uint32_t index : indices) {
            result.indices.push_back(renamed[index]);
        }
        return result;
    }

    ModelReducedMesh ThinModelCards(const ModelMeshView& mesh, float ratio, ModelCards rule) {
        const ModelTriangles triangles = WeldModelTriangles(mesh);
        const double share = eastl::clamp(static_cast<double>(ratio), 0.0, 1.0);
        Vector<Piece> pieces = SplitPieces(triangles);

        Vector<uint32_t> cards;
        Vector<uint32_t> surfaces;  // the corners of the pieces that are no cards
        double totalArea = 0.0;
        for (uint32_t i = 0; i < pieces.size(); ++i) {
            bool isCard = rule != ModelCards::None && pieces[i].triangles.size() <= kMaxCardTriangles;
            if (isCard) {
                Measure(pieces[i], mesh, triangles);
                isCard = rule == ModelCards::CutOut || IsOpenOrEmpty(pieces[i], mesh, triangles);
            }
            if (!isCard) {
                AppendTriangles(pieces[i], triangles, surfaces);
                continue;
            }
            totalArea += pieces[i].area;
            cards.push_back(i);
        }

        Vector<Vec3> positions(mesh.positions.begin(), mesh.positions.end());
        Vector<uint32_t> indices;
        if (!cards.empty()) {
            ChooseCards(pieces, cards, share);
            double keptArea = 0.0;
            for (const uint32_t card : cards) {
                keptArea += pieces[card].isKept ? pieces[card].area : 0.0;
            }
            const double scale = eastl::min(static_cast<double>(kMaxCardScale), std::sqrt(totalArea / keptArea));
            Vector<uint8_t> isMoved(mesh.positions.size(), 0);
            for (const uint32_t card : cards) {
                const Piece& piece = pieces[card];
                if (!piece.isKept) {
                    continue;
                }
                const size_t first = indices.size();
                AppendTriangles(piece, triangles, indices);
                for (size_t i = first; i < indices.size(); ++i) {
                    const uint32_t vertex = indices[i];
                    if (isMoved[vertex] == 0) {
                        isMoved[vertex] = 1;
                        positions[vertex] = (piece.middle + (Vec3d{mesh.positions[vertex]} - piece.middle) * scale).ToFloat();
                    }
                }
            }
        }

        if (!surfaces.empty()) {
            ModelMeshView large = mesh;
            large.indices = surfaces;
            const auto target = static_cast<size_t>(std::lround(share * static_cast<double>(surfaces.size() / kCorners)));
            const Vector<uint32_t> simplified = SimplifyModelMesh(large, eastl::max<size_t>(target, 1));
            indices.insert(indices.end(), simplified.begin(), simplified.end());
        }

        ModelMeshView moved = mesh;
        moved.positions = positions;
        return CompactModelMesh(moved, indices);
    }

}  // namespace BECore
