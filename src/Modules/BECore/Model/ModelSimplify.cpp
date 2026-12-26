#include "ModelSimplify.h"

#include <BECore/Math/Vec3d.h>
#include <EASTL/algorithm.h>
#include <EASTL/heap.h>
#include <EASTL/sort.h>
#include <bit>
#include <cmath>
#include <limits>

namespace BECore {

    namespace {

        constexpr uint32_t kCorners = 3;
        /// How much more than a face a border or a seam edge holds its line
        constexpr double kEdgeQuadricWeight = 10.0;
        /// The price of giving a corner a vertex whose normal differs, per unit of (1 - cosine)
        constexpr double kNormalWeight = 0.5;
        /// The price of giving a corner a vertex that another joint moves most
        constexpr double kJointWeight = 1.0;
        /// Where many collapses cost nothing, as on a flat face, the short edges go first and the triangles stay even
        constexpr double kLengthWeight = 1e-3;
        /// The most a face may turn in one collapse, as the cosine of the angle
        constexpr double kMinFlipCos = 0.2;
        /// In the normalized size of the mesh, whose largest side is 1
        constexpr double kMinDoubledArea = 1e-12;

        constexpr uint32_t kNone = std::numeric_limits<uint32_t>::max();

        struct PlaceKey {
            Array<uint32_t, 3> bits;
            uint32_t vertex = 0;
        };

        uint32_t BitsOf(float value) {
            return std::bit_cast<uint32_t>(value == 0.0f ? 0.0f : value);
        }

        bool IsFinite(const Vec3& point) {
            return std::isfinite(point.x) && std::isfinite(point.y) && std::isfinite(point.z);
        }

        /// The sum of weighted squared distances to planes, as the symmetric form v^T A v + 2 b v + c
        struct Quadric {
            double xx = 0.0;
            double xy = 0.0;
            double xz = 0.0;
            double yy = 0.0;
            double yz = 0.0;
            double zz = 0.0;
            Vec3d b;
            double c = 0.0;

            void AddPlane(const Vec3d& normal, const Vec3d& point, double weight) {
                const double d = -Dot(normal, point);
                xx += weight * normal.x * normal.x;
                xy += weight * normal.x * normal.y;
                xz += weight * normal.x * normal.z;
                yy += weight * normal.y * normal.y;
                yz += weight * normal.y * normal.z;
                zz += weight * normal.z * normal.z;
                b = b + normal * (weight * d);
                c += weight * d * d;
            }

            void Add(const Quadric& other) {
                xx += other.xx;
                xy += other.xy;
                xz += other.xz;
                yy += other.yy;
                yz += other.yz;
                zz += other.zz;
                b = b + other.b;
                c += other.c;
            }

            [[nodiscard]] double At(const Vec3d& p) const {
                const Vec3d row{xx * p.x + xy * p.y + xz * p.z, xy * p.x + yy * p.y + yz * p.z, xz * p.x + yz * p.y + zz * p.z};
                return Dot(p, row) + 2.0 * Dot(b, p) + c;
            }
        };

        /// An edge of the triangles around one place, to its neighbour
        struct Spoke {
            uint32_t place = 0;
            uint32_t triangles = 0;
            uint32_t ownWedge = 0;
            uint32_t farWedge = 0;
            bool seam = false;  ///< the two sides have other UVs at both ends
        };

        using Spokes = SmallVector<Spoke, 16>;

        /// The corners of a removed triangle at the two ends of the collapsed edge
        struct EdgeWedges {
            uint32_t from = 0;
            uint32_t to = 0;
        };

        /// What a collapse changes: the triangles it removes and the vertex each moved corner gets
        struct Collapse {
            struct Move {
                uint32_t corner = 0;
                uint32_t wedge = 0;
            };
            SmallVector<uint32_t, 2> removed;
            SmallVector<Move, 16> moves;
            double cost = 0.0;
        };

        struct Candidate {
            double cost = 0.0;
            uint32_t from = 0;
            uint32_t version = 0;
        };

        /// The order of the heap, whose front is the largest: the cheapest first, ties by place
        bool IsWorse(const Candidate& a, const Candidate& b) {
            return a.cost != b.cost ? a.cost > b.cost : a.from > b.from;
        }

        class Simplifier {
        public:
            explicit Simplifier(const ModelMeshView& mesh)
                : _mesh(mesh), _triangles(WeldModelTriangles(mesh)), _hasNormals(mesh.normals.size() == mesh.positions.size()), _hasUvs(mesh.uvs.size() == mesh.positions.size()),
                  _hasInfluences(mesh.influences.size() == mesh.positions.size()) {}

            Vector<uint32_t> Run(size_t targetTriangles) {
                const size_t count = _triangles.corners.size() / kCorners;
                if (count <= targetTriangles) {
                    return std::move(_triangles.corners);
                }
                Build(count);
                for (uint32_t place = 0; place < _triangles.placeCount; ++place) {
                    Push(place);
                }
                while (_alive > targetTriangles && !_heap.empty()) {
                    eastl::pop_heap(_heap.begin(), _heap.end(), IsWorse);
                    const Candidate next = _heap.back();
                    _heap.pop_back();
                    if (next.version != _versions[next.from]) {
                        continue;
                    }
                    // Evaluated again: what it depends on may have changed two edges away, where no version is raised
                    Collapse best;
                    const uint32_t to = FindBest(next.from, best);
                    if (to == kNone) {
                        continue;
                    }
                    if (best.cost > next.cost) {
                        PushCandidate({best.cost, next.from, next.version});
                        continue;
                    }
                    Apply(next.from, to, best);
                }

                Vector<uint32_t> result;
                result.reserve(_alive * kCorners);
                for (size_t triangle = 0; triangle < count; ++triangle) {
                    if (_live[triangle] != 0) {
                        const uint32_t* corners = _triangles.corners.data() + triangle * kCorners;
                        result.insert(result.end(), corners, corners + kCorners);
                    }
                }
                return result;
            }

        private:
            [[nodiscard]] uint32_t PlaceOf(uint32_t wedge) const {
                return _triangles.places[wedge];
            }

            [[nodiscard]] uint32_t PlaceAt(uint32_t corner) const {
                return PlaceOf(_triangles.corners[corner]);
            }

            /// The corner of @p triangle at @p place, kNone when it has none
            [[nodiscard]] uint32_t CornerAt(uint32_t triangle, uint32_t place) const {
                for (uint32_t corner = triangle * kCorners; corner < triangle * kCorners + kCorners; ++corner) {
                    if (PlaceAt(corner) == place) {
                        return corner;
                    }
                }
                return kNone;
            }

            [[nodiscard]] Vec2 UvOf(uint32_t wedge) const {
                return _hasUvs ? _mesh.uvs[wedge] : Vec2{};
            }

            [[nodiscard]] double NormalAgreement(uint32_t a, uint32_t b) const {
                if (!_hasNormals) {
                    return 1.0;
                }
                return Dot(Vec3d(_mesh.normals[a]).Normalized(), Vec3d(_mesh.normals[b]).Normalized());
            }

            [[nodiscard]] uint32_t DominantJoint(uint32_t wedge) const {
                const ModelSkinInfluence& influence = _mesh.influences[wedge];
                size_t strongest = 0;
                for (size_t slot = 1; slot < kInfluencesPerVertex; ++slot) {
                    if (influence.weights[slot] > influence.weights[strongest]) {
                        strongest = slot;
                    }
                }
                return influence.joints[strongest];
            }

            /// Twice the area of the triangle along its normal
            [[nodiscard]] Vec3d Doubled(uint32_t a, uint32_t b, uint32_t c) const {
                return Cross(_points[b] - _points[a], _points[c] - _points[a]);
            }

            uint32_t ComponentOf(uint32_t place) {
                while (_components[place] != place) {
                    _components[place] = _components[_components[place]];
                    place = _components[place];
                }
                return place;
            }

            void Build(size_t count) {
                const uint32_t places = _triangles.placeCount;
                _points.resize(places);
                _around.resize(places);
                _valence.resize(places, 0);
                _versions.resize(places, 0);
                _quadrics.resize(places);
                _components.resize(places);
                _live.resize(count, 1);
                _facing.resize(count);
                _alive = count;

                // Centered and scaled to a size of 1: the thresholds and the prices then mean the same for any mesh
                Vec3d low{_mesh.positions[_triangles.corners[0]]};
                Vec3d high = low;
                for (const uint32_t wedge : _triangles.corners) {
                    const Vec3d point{_mesh.positions[wedge]};
                    low = {eastl::min(low.x, point.x), eastl::min(low.y, point.y), eastl::min(low.z, point.z)};
                    high = {eastl::max(high.x, point.x), eastl::max(high.y, point.y), eastl::max(high.z, point.z)};
                }
                const Vec3d center = (low + high) * 0.5;
                const Vec3d size = high - low;
                const double largest = eastl::max(size.x, eastl::max(size.y, size.z));
                for (const uint32_t wedge : _triangles.corners) {
                    _points[PlaceOf(wedge)] = (Vec3d{_mesh.positions[wedge]} - center) / largest;
                }

                for (uint32_t place = 0; place < places; ++place) {
                    _components[place] = place;
                }
                for (uint32_t triangle = 0; triangle < count; ++triangle) {
                    const uint32_t first = triangle * kCorners;
                    const uint32_t a = PlaceAt(first);
                    const uint32_t b = PlaceAt(first + 1);
                    const uint32_t c = PlaceAt(first + 2);
                    for (const uint32_t place : {a, b, c}) {
                        _around[place].push_back(triangle);
                        ++_valence[place];
                    }
                    const uint32_t root = ComponentOf(a);
                    _components[ComponentOf(b)] = root;
                    _components[ComponentOf(c)] = root;

                    const Vec3d doubled = Doubled(a, b, c);
                    _facing[triangle] = doubled.Normalized();
                    const double area = doubled.Length() * 0.5;
                    for (const uint32_t place : {a, b, c}) {
                        _quadrics[place].AddPlane(_facing[triangle], _points[a], area);
                    }
                }
                _componentTriangles.resize(places, 0);
                for (uint32_t triangle = 0; triangle < count; ++triangle) {
                    ++_componentTriangles[ComponentOf(PlaceAt(triangle * kCorners))];
                }
                AddEdgeQuadrics(count);
            }

            /// Planes through the borders and the seams, upright on their faces, so that their lines are expensive to move
            void AddEdgeQuadrics(size_t count) {
                struct Edge {
                    uint64_t key = 0;
                    uint32_t triangle = 0;
                    uint32_t low = 0;  ///< the wedge at the lower place
                    uint32_t high = 0;
                };
                Vector<Edge> edges;
                edges.reserve(count * kCorners);
                for (uint32_t triangle = 0; triangle < count; ++triangle) {
                    for (uint32_t side = 0; side < kCorners; ++side) {
                        uint32_t low = _triangles.corners[triangle * kCorners + side];
                        uint32_t high = _triangles.corners[triangle * kCorners + (side + 1) % kCorners];
                        if (PlaceOf(low) > PlaceOf(high)) {
                            eastl::swap(low, high);
                        }
                        edges.push_back({(uint64_t{PlaceOf(low)} << 32) | PlaceOf(high), triangle, low, high});
                    }
                }
                eastl::sort(edges.begin(), edges.end(), [](const Edge& a, const Edge& b) { return a.key != b.key ? a.key < b.key : a.triangle < b.triangle; });

                const auto hold = [this](const Edge& edge) {
                    const uint32_t from = PlaceOf(edge.low);
                    const uint32_t to = PlaceOf(edge.high);
                    const Vec3d along = _points[to] - _points[from];
                    const Vec3d normal = Cross(along, _facing[edge.triangle]).Normalized();
                    const double weight = kEdgeQuadricWeight * along.LengthSquared();
                    _quadrics[from].AddPlane(normal, _points[from], weight);
                    _quadrics[to].AddPlane(normal, _points[from], weight);
                };
                for (size_t first = 0; first < edges.size();) {
                    size_t end = first + 1;
                    while (end < edges.size() && edges[end].key == edges[first].key) {
                        ++end;
                    }
                    if (end - first == 1) {
                        hold(edges[first]);
                    } else if (end - first == 2 && UvOf(edges[first].low) != UvOf(edges[first + 1].low) && UvOf(edges[first].high) != UvOf(edges[first + 1].high)) {
                        hold(edges[first]);
                        hold(edges[first + 1]);
                    }
                    first = end;
                }
            }

            /// The living triangles around @p place. Dead ones are dropped here and not where they die, or a hub would be searched once per
            /// triangle it loses
            const Vector<uint32_t>& Around(uint32_t place) {
                Vector<uint32_t>& list = _around[place];
                if (list.size() != _valence[place]) {
                    list.erase(eastl::remove_if(list.begin(), list.end(), [this](uint32_t triangle) { return _live[triangle] == 0; }), list.end());
                }
                return list;
            }

            void CollectSpokes(uint32_t place, Spokes& spokes) {
                for (const uint32_t triangle : Around(place)) {
                    const uint32_t own = CornerAt(triangle, place);
                    const uint32_t first = triangle * kCorners;
                    for (uint32_t corner = first; corner < first + kCorners; ++corner) {
                        if (corner == own) {
                            continue;
                        }
                        const uint32_t ownWedge = _triangles.corners[own];
                        const uint32_t farWedge = _triangles.corners[corner];
                        const uint32_t far = PlaceOf(farWedge);
                        auto known = eastl::find_if(spokes.begin(), spokes.end(), [far](const Spoke& spoke) { return spoke.place == far; });
                        if (known == spokes.end()) {
                            spokes.push_back({far, 1, ownWedge, farWedge, false});
                        } else {
                            ++known->triangles;
                            known->seam = known->triangles == 2 && UvOf(known->ownWedge) != UvOf(ownWedge) && UvOf(known->farWedge) != UvOf(farWedge);
                        }
                    }
                }
            }

            /// The place @p from is best collapsed onto, with the change in @p best; kNone when no collapse is allowed
            uint32_t FindBest(uint32_t from, Collapse& best) {
                if (_valence[from] == 0 || _valence[from] > kMaxSimplifyValence) {
                    return kNone;
                }
                Spokes spokes;
                CollectSpokes(from, spokes);
                uint32_t borders = 0;
                uint32_t seams = 0;
                for (const Spoke& spoke : spokes) {
                    if (spoke.triangles > 2) {
                        return kNone;
                    }
                    borders += spoke.triangles == 1 ? 1 : 0;
                    seams += spoke.seam ? 1 : 0;
                }
                // More than two border edges meet where two borders touch: moving that vertex would drag one of them
                if (borders != 0 && (borders != 2 || seams != 0)) {
                    return kNone;
                }

                uint32_t bestPlace = kNone;
                Collapse collapse;
                for (const Spoke& spoke : spokes) {
                    if ((borders != 0 && spoke.triangles != 1) || (seams != 0 && !spoke.seam)) {
                        continue;
                    }
                    if (!TryCollapse(from, spoke, spokes, collapse)) {
                        continue;
                    }
                    if (bestPlace == kNone || collapse.cost < best.cost || (collapse.cost == best.cost && spoke.place < bestPlace)) {
                        bestPlace = spoke.place;
                        eastl::swap(best, collapse);
                    }
                }
                return bestPlace;
            }

            bool TryCollapse(uint32_t from, const Spoke& spoke, const Spokes& spokes, Collapse& collapse) {
                const uint32_t to = spoke.place;
                const uint32_t shared = spoke.triangles;
                if (_valence[to] > kMaxSimplifyValence || _valence[from] + _valence[to] > kMaxSimplifyValence + 2 * shared) {
                    return false;
                }
                if (_componentTriangles[ComponentOf(from)] <= shared) {
                    return false;
                }
                const Vector<uint32_t>& fromTriangles = Around(from);
                const Vector<uint32_t>& toTriangles = Around(to);

                collapse.removed.clear();
                collapse.moves.clear();
                SmallVector<EdgeWedges, 2> wedges;
                SmallVector<uint32_t, 2> thirds;
                for (const uint32_t triangle : fromTriangles) {
                    const uint32_t atTo = CornerAt(triangle, to);
                    if (atTo == kNone) {
                        continue;
                    }
                    const uint32_t atFrom = CornerAt(triangle, from);
                    collapse.removed.push_back(triangle);
                    const EdgeWedges pair{_triangles.corners[atFrom], _triangles.corners[atTo]};
                    for (const EdgeWedges& other : wedges) {
                        // One side of the edge at `from` and two at `to`: a corner could not tell which it belongs to
                        if (UvOf(other.from) == UvOf(pair.from) && UvOf(other.to) != UvOf(pair.to)) {
                            return false;
                        }
                    }
                    wedges.push_back(pair);
                    const uint32_t first = triangle * kCorners;
                    for (uint32_t corner = first; corner < first + kCorners; ++corner) {
                        if (corner != atFrom && corner != atTo) {
                            thirds.push_back(PlaceAt(corner));
                        }
                    }
                }

                // A neighbour of both ends outside the removed triangles would get a second edge to `to`
                for (const uint32_t triangle : toTriangles) {
                    const uint32_t first = triangle * kCorners;
                    for (uint32_t corner = first; corner < first + kCorners; ++corner) {
                        const uint32_t place = PlaceAt(corner);
                        if (place == to || place == from || eastl::find(thirds.begin(), thirds.end(), place) != thirds.end()) {
                            continue;
                        }
                        if (eastl::find_if(spokes.begin(), spokes.end(), [place](const Spoke& other) { return other.place == place; }) != spokes.end()) {
                            return false;
                        }
                    }
                }

                const Vec3d step = _points[from] - _points[to];
                const double lengthSquared = step.LengthSquared();
                double penalty = 0.0;
                for (const uint32_t triangle : fromTriangles) {
                    if (CornerAt(triangle, to) != kNone) {
                        continue;
                    }
                    const uint32_t first = triangle * kCorners;
                    const uint32_t moved = CornerAt(triangle, from);
                    const uint32_t a = PlaceAt(first + (moved - first + 1) % kCorners);
                    const uint32_t b = PlaceAt(first + (moved - first + 2) % kCorners);
                    // The same two places beside `to` already: the collapse would lay one face on another
                    for (const uint32_t other : toTriangles) {
                        if (CornerAt(other, from) == kNone && CornerAt(other, a) != kNone && CornerAt(other, b) != kNone) {
                            return false;
                        }
                    }

                    const Vec3d before = Doubled(from, a, b);
                    const Vec3d after = Doubled(to, a, b);
                    const double afterLength = after.Length();
                    if (!(afterLength > kMinDoubledArea)) {
                        return false;
                    }
                    const Vec3d facing = after / afterLength;
                    if (Dot(before.Normalized(), facing) < kMinFlipCos || !(Dot(_facing[triangle], facing) > 0.0)) {
                        return false;
                    }

                    const uint32_t wedge = _triangles.corners[moved];
                    const uint32_t target = TargetWedge(wedge, wedges, to, toTriangles);
                    if (target == kNone) {
                        return false;
                    }
                    collapse.moves.push_back({moved, target});
                    const bool isDirect = eastl::find_if(wedges.begin(), wedges.end(), [wedge](const EdgeWedges& pair) { return pair.from == wedge; }) != wedges.end();
                    if (!isDirect) {
                        penalty += kNormalWeight * eastl::max(0.0, 1.0 - NormalAgreement(wedge, target)) * lengthSquared * afterLength * 0.5;
                    }
                    if (_hasInfluences && DominantJoint(wedge) != DominantJoint(target)) {
                        penalty += kJointWeight * lengthSquared * before.Length() * 0.5;
                    }
                }

                Quadric sum = _quadrics[from];
                sum.Add(_quadrics[to]);
                collapse.cost = sum.At(_points[to]) + penalty + kLengthWeight * lengthSquared * lengthSquared;
                return true;
            }

            /// The vertex at `to` for a corner that had @p wedge: the one across a removed triangle, else the one of the same UV side with the
            /// nearest normal; kNone when @p wedge has a UV side of its own that does not reach the edge
            [[nodiscard]] uint32_t TargetWedge(uint32_t wedge, const SmallVector<EdgeWedges, 2>& wedges, uint32_t to, const Vector<uint32_t>& toTriangles) const {
                const EdgeWedges* side = nullptr;
                for (const EdgeWedges& pair : wedges) {
                    if (pair.from == wedge) {
                        return pair.to;
                    }
                    if (side == nullptr && UvOf(pair.from) == UvOf(wedge)) {
                        side = &pair;
                    }
                }
                if (side == nullptr) {
                    return kNone;
                }
                uint32_t best = side->to;
                double agreement = NormalAgreement(wedge, best);
                const Vec2 uv = UvOf(best);
                for (const uint32_t triangle : toTriangles) {
                    const uint32_t other = _triangles.corners[CornerAt(triangle, to)];
                    if (UvOf(other) != uv) {
                        continue;
                    }
                    const double otherAgreement = NormalAgreement(wedge, other);
                    if (otherAgreement > agreement) {
                        best = other;
                        agreement = otherAgreement;
                    }
                }
                return best;
            }

            void Apply(uint32_t from, uint32_t to, const Collapse& collapse) {
                Spokes old;
                CollectSpokes(from, old);
                for (const uint32_t triangle : collapse.removed) {
                    _live[triangle] = 0;
                    --_alive;
                    --_componentTriangles[ComponentOf(from)];
                    for (uint32_t corner = triangle * kCorners; corner < triangle * kCorners + kCorners; ++corner) {
                        --_valence[PlaceAt(corner)];
                    }
                }
                for (const Collapse::Move& move : collapse.moves) {
                    _triangles.corners[move.corner] = move.wedge;
                    _around[to].push_back(move.corner / kCorners);
                    ++_valence[to];
                }
                _valence[from] = 0;
                _around[from].clear();
                _quadrics[to].Add(_quadrics[from]);

                Spokes now;
                CollectSpokes(to, now);
                SmallVector<uint32_t, 32> changed;
                changed.push_back(to);
                for (const Spokes* spokes : {&old, &now}) {
                    for (const Spoke& spoke : *spokes) {
                        if (spoke.place != from && eastl::find(changed.begin(), changed.end(), spoke.place) == changed.end()) {
                            changed.push_back(spoke.place);
                        }
                    }
                }
                ++_versions[from];
                for (const uint32_t place : changed) {
                    ++_versions[place];
                    Push(place);
                }
            }

            void Push(uint32_t place) {
                Collapse best;
                if (FindBest(place, best) != kNone) {
                    PushCandidate({best.cost, place, _versions[place]});
                }
            }

            void PushCandidate(const Candidate& candidate) {
                _heap.push_back(candidate);
                eastl::push_heap(_heap.begin(), _heap.end(), IsWorse);
            }

            const ModelMeshView& _mesh;
            ModelTriangles _triangles;  ///< the corners change as edges collapse
            const bool _hasNormals;
            const bool _hasUvs;
            const bool _hasInfluences;

            Vector<Vec3d> _points;  ///< per place
            Vector<Vector<uint32_t>> _around;
            Vector<uint32_t> _valence;  ///< living triangles per place
            Vector<uint32_t> _versions;
            Vector<Quadric> _quadrics;
            Vector<uint32_t> _components;  ///< a union-find over places
            Vector<uint32_t> _componentTriangles;
            Vector<uint8_t> _live;    ///< per triangle
            Vector<Vec3d> _facing;    ///< per triangle: its unit normal in the input
            Vector<Candidate> _heap;  ///< stale entries stay in it and are told by their version
            size_t _alive = 0;
        };

    }  // namespace

    ModelTriangles WeldModelTriangles(const ModelMeshView& mesh) {
        ModelTriangles result;
        Vector<PlaceKey> keys;
        keys.reserve(mesh.positions.size());
        for (uint32_t i = 0; i < mesh.positions.size(); ++i) {
            const Vec3& p = mesh.positions[i];
            keys.push_back({{BitsOf(p.x), BitsOf(p.y), BitsOf(p.z)}, i});
        }
        eastl::sort(keys.begin(), keys.end(), [](const PlaceKey& a, const PlaceKey& b) { return a.bits != b.bits ? a.bits < b.bits : a.vertex < b.vertex; });
        result.places.resize(mesh.positions.size());
        for (size_t i = 0; i < keys.size(); ++i) {
            if (i == 0 || keys[i].bits != keys[i - 1].bits) {
                ++result.placeCount;
            }
            result.places[keys[i].vertex] = result.placeCount - 1;
        }

        result.corners.reserve(mesh.indices.size());
        for (size_t first = 0; first + kCorners <= mesh.indices.size(); first += kCorners) {
            const uint32_t* corners = mesh.indices.data() + first;
            const uint32_t a = corners[0];
            const uint32_t b = corners[1];
            const uint32_t c = corners[2];
            const size_t count = mesh.positions.size();
            if (a >= count || b >= count || c >= count || result.places[a] == result.places[b] || result.places[b] == result.places[c] || result.places[c] == result.places[a]) {
                continue;
            }
            if (!IsFinite(mesh.positions[a]) || !IsFinite(mesh.positions[b]) || !IsFinite(mesh.positions[c])) {
                continue;
            }
            const Vec3d origin{mesh.positions[a]};
            if (!(Cross(Vec3d{mesh.positions[b]} - origin, Vec3d{mesh.positions[c]} - origin).LengthSquared() > 0.0)) {
                continue;
            }
            result.corners.insert(result.corners.end(), corners, corners + kCorners);
        }
        return result;
    }

    Vector<uint32_t> SimplifyModelMesh(const ModelMeshView& mesh, size_t targetTriangles) {
        return Simplifier(mesh).Run(targetTriangles);
    }

}  // namespace BECore
