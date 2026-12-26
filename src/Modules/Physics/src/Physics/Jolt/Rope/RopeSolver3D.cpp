#include "RopeSolver3D.h"

namespace BECore {

    namespace {

        /// Of the constraint between every second particle at stiffness 0.5, in m/N
        constexpr float kBendCompliance = 1e-5f;
        /// Added to the diagonal of the length equations, which are singular for a straight chain between two pins
        constexpr float kRegularization = 1e-4f;
        /// The farthest the length equations move a particle in a substep, in segment lengths: a chain squeezed almost straight between its pins
        /// asks for a step its linear equations cannot take
        constexpr float kMaxCorrection = 1.0f;
        /// Shorter than this a segment or a push has no direction, in metres
        constexpr float kMinLength = 1e-6f;

        /// The direction of @p vector of the length @p length, down when it has none
        [[nodiscard]] JPH::Vec3 DirectionOf(const JPH::Vec3& vector, float length) {
            return length > kMinLength ? vector / length : -JPH::Vec3::sAxisY();
        }

    }  // namespace

    void RopeSolver3D::Lay(Span<const JPH::Vec3> points, Span<const float> restLengths) {
        ASSERT(points.size() >= 2 && restLengths.size() + 1 == points.size());

        const size_t particles = points.size();
        const size_t segments = restLengths.size();
        _positions.assign(points.begin(), points.end());
        _previous.assign(points.begin(), points.end());
        _targets.assign(points.begin(), points.end());
        _sources.assign(points.begin(), points.end());
        _inverseMasses.assign(particles, 1.0f);
        _restLengths.assign(restLengths.begin(), restLengths.end());
        _lengths.assign(restLengths.begin(), restLengths.end());
        _directions.assign(segments, JPH::Vec3::sZero());
        _upper.assign(segments, 0.0f);
        _lambdas.assign(segments, 0.0f);
        _clamped = {};
    }

    void RopeSolver3D::Pin(uint32_t particle, const JPH::Vec3& target) {
        _inverseMasses[particle] = 0.0f;
        _targets[particle] = target;
    }

    void RopeSolver3D::Unpin(uint32_t particle) {
        _inverseMasses[particle] = 1.0f;
    }

    void RopeSolver3D::Translate(const JPH::Vec3& by) {
        for (Vector<JPH::Vec3>* const places : {&_positions, &_previous, &_targets, &_sources}) {
            for (JPH::Vec3& place : *places) {
                place += by;
            }
        }
    }

    size_t RopeSolver3D::EndSlot(uint32_t particle) const {
        ASSERT(particle == 0 || particle + 1 == _positions.size());
        return particle == 0 ? 0 : 1;
    }

    void RopeSolver3D::HoldEnd(uint32_t end, const JPH::Vec3& target, const Optional<JPH::Vec3>& axis) {
        const size_t slot = EndSlot(end);
        Pin(end, target);
        // A chain of one segment has no neighbour to hold: the other end is it
        if (!axis || _positions.size() < 3) {
            ReleaseClamp(end);
            return;
        }
        const uint32_t neighbour = slot == 0 ? 1 : end - 1;
        Pin(neighbour, target + *axis * _restLengths[slot == 0 ? 0 : end - 1]);
        _clamped[slot] = true;
    }

    void RopeSolver3D::ReleaseEnd(uint32_t end) {
        ReleaseClamp(end);
        Unpin(end);
    }

    void RopeSolver3D::ReleaseClamp(uint32_t end) {
        const size_t slot = EndSlot(end);
        if (!_clamped[slot]) {
            return;
        }
        _clamped[slot] = false;
        const uint32_t neighbour = slot == 0 ? 1 : end - 1;
        // In a chain of two segments the clamps of both ends hold one particle
        const uint32_t otherNeighbour = slot == 0 ? static_cast<uint32_t>(_positions.size()) - 2 : 1;
        if (!_clamped[1 - slot] || neighbour != otherNeighbour) {
            Unpin(neighbour);
        }
    }

    JPH::AABox RopeSolver3D::GetReach(const RopeStep3D& step, float margin) const {
        JPH::AABox reach;
        float longest = 0.0f;
        const JPH::Vec3 fall = step.gravity * (step.seconds * step.seconds);
        for (size_t i = 0; i < _positions.size(); ++i) {
            const JPH::Vec3 position = _positions[i];
            reach.Encapsulate(position);
            // At the speed of its last substep for all of those to come, which have the same length in a world of fixed steps
            reach.Encapsulate(_inverseMasses[i] == 0.0f ? _targets[i] : position + (position - _previous[i]) * static_cast<float>(kSubsteps) + fall);
        }
        for (const float length : _restLengths) {
            longest = eastl::max(longest, length);
        }
        // A segment's length more: what the constraints and the pushes move a particle by beside that
        reach.ExpandBy(JPH::Vec3::sReplicate(longest + margin));
        return reach;
    }

    void RopeSolver3D::Step(const RopeStep3D& step, RopeCollider3D collide) {
        if (_positions.empty() || !(step.seconds > 0.0f)) {
            return;
        }
        const float substep = step.seconds / static_cast<float>(kSubsteps);
        const bool bends = step.stiffness > 0.0f;
        const float compliance = bends ? kBendCompliance * (1.0f - eastl::min(step.stiffness, 1.0f)) / step.stiffness / (substep * substep) : 0.0f;

        _sources.assign(_positions.begin(), _positions.end());
        for (int i = 0; i < kSubsteps; ++i) {
            Integrate(step, substep, static_cast<float>(i + 1) / static_cast<float>(kSubsteps));
            StretchToPins();
            if (bends) {
                Bend(compliance, (i & 1) != 0);
            }
            SolveLengths();
            Collide(step.friction, collide);
        }
    }

    void RopeSolver3D::Integrate(const RopeStep3D& step, float substep, float share) {
        const JPH::Vec3 fall = step.gravity * (substep * substep);
        const float keep = eastl::max(0.0f, 1.0f - step.damping * substep);
        for (size_t i = 0; i < _positions.size(); ++i) {
            const JPH::Vec3 position = _positions[i];
            if (_inverseMasses[i] == 0.0f) {
                // The last substep takes the target itself, not what the rounded share of the way to it gives
                _positions[i] = share < 1.0f ? _sources[i] + (_targets[i] - _sources[i]) * share : _targets[i];
            } else {
                _positions[i] = position + (position - _previous[i]) * keep + fall;
            }
            _previous[i] = position;
        }
    }

    void RopeSolver3D::StretchToPins() {
        size_t pin = _positions.size();
        float rest = 0.0f;
        for (size_t i = 0; i < _positions.size(); ++i) {
            if (_inverseMasses[i] == 0.0f) {
                if (pin < i) {
                    const float chord = (_positions[i] - _positions[pin]).Length();
                    const float stretch = chord > rest ? chord / rest : 1.0f;
                    for (size_t segment = pin; segment < i; ++segment) {
                        _lengths[segment] = _restLengths[segment] * stretch;
                    }
                }
                pin = i;
                rest = 0.0f;
            }
            if (i < _restLengths.size()) {
                rest += _restLengths[i];
                _lengths[i] = _restLengths[i];
            }
        }
    }

    void RopeSolver3D::Bend(float compliance, bool backwards) {
        const size_t count = _positions.size() < 3 ? 0 : _positions.size() - 2;
        for (size_t step = 0; step < count; ++step) {
            const size_t first = backwards ? count - 1 - step : step;
            const size_t last = first + 2;
            const float weight = _inverseMasses[first] + _inverseMasses[last];
            if (weight == 0.0f) {
                continue;
            }
            const JPH::Vec3 delta = _positions[last] - _positions[first];
            const float length = delta.Length();
            const float error = length - (_lengths[first] + _lengths[first + 1]);
            const JPH::Vec3 correction = DirectionOf(delta, length) * (error / (weight + compliance));
            _positions[first] += correction * _inverseMasses[first];
            _positions[last] -= correction * _inverseMasses[last];
        }
    }

    // One Newton step over all the lengths at once. In a chain the equation of a segment meets only those of its two neighbours, so the system is
    // tridiagonal and solved in one pass, and the chain does not stretch however many segments it has
    void RopeSolver3D::SolveLengths() {
        const size_t segments = _restLengths.size();
        float lower = 0.0f;
        for (size_t i = 0; i < segments; ++i) {
            const JPH::Vec3 delta = _positions[i + 1] - _positions[i];
            const float length = delta.Length();
            _directions[i] = DirectionOf(delta, length);

            const float weight = _inverseMasses[i] + _inverseMasses[i + 1];
            // A segment between two pins has no equation; its neighbours do not meet it, as the particle they share has no weight
            const float diagonal = weight > 0.0f ? weight * (1.0f + kRegularization) : 1.0f;
            const float error = weight > 0.0f ? _lengths[i] - length : 0.0f;

            const float pivot = i == 0 ? diagonal : diagonal - lower * _upper[i - 1];
            _lambdas[i] = (i == 0 ? error : error - lower * _lambdas[i - 1]) / pivot;
            if (i + 1 < segments) {
                const JPH::Vec3 next = _positions[i + 2] - _positions[i + 1];
                lower = -_inverseMasses[i + 1] * _directions[i].Dot(DirectionOf(next, next.Length()));
                _upper[i] = lower / pivot;
            }
        }
        for (size_t i = segments - 1; i > 0; --i) {
            _lambdas[i - 1] -= _upper[i - 1] * _lambdas[i];
        }

        for (size_t i = 0; i <= segments; ++i) {
            if (_inverseMasses[i] == 0.0f) {
                continue;
            }
            JPH::Vec3 correction = JPH::Vec3::sZero();
            if (i > 0) {
                correction += _directions[i - 1] * _lambdas[i - 1];
            }
            if (i < segments) {
                correction -= _directions[i] * _lambdas[i];
            }
            const float limit = kMaxCorrection * _lengths[eastl::min(i, segments - 1)];
            const float length = correction.Length();
            _positions[i] += length > limit ? correction * (limit / length) : correction;
        }
    }

    void RopeSolver3D::Collide(float friction, RopeCollider3D collide) {
        for (uint32_t i = 0; i < _positions.size(); ++i) {
            if (_inverseMasses[i] != 0.0f) {
                Push(i, collide(_positions[i]), friction);
            }
        }
        for (uint32_t i = 0; i < _restLengths.size(); ++i) {
            const float weight = _inverseMasses[i] + _inverseMasses[i + 1];
            if (weight == 0.0f) {
                continue;
            }
            // Shared so that the middle moves by the whole push, a free end by twice it next to a pinned one
            const JPH::Vec3 push = collide((_positions[i] + _positions[i + 1]) * 0.5f) * (2.0f / weight);
            Push(i, push * _inverseMasses[i], friction);
            Push(i + 1, push * _inverseMasses[i + 1], friction);
        }
    }

    void RopeSolver3D::Push(uint32_t particle, const JPH::Vec3& push, float friction) {
        const float depth = push.Length();
        if (depth <= kMinLength) {
            return;
        }
        const JPH::Vec3 normal = push / depth;
        JPH::Vec3& position = _positions[particle];
        const float approach = (position - _previous[particle]).Dot(normal);
        position += push;

        // The push takes the particle out and gives it no speed away from the obstacle, else what starts deep inside one is thrown
        const float gained = depth + eastl::min(approach, 0.0f);
        if (gained > 0.0f) {
            _previous[particle] += normal * gained;
        }
        const JPH::Vec3 moved = position - _previous[particle];
        const JPH::Vec3 along = moved - normal * moved.Dot(normal);
        const float slide = along.Length();
        if (slide > kMinLength) {
            position -= along * eastl::min(1.0f, friction * depth / slide);
        }
    }

}  // namespace BECore
