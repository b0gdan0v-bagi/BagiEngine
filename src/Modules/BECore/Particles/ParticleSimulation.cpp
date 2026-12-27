#include "ParticleSimulation.h"

#include <BECore/Animation/Easing.h>
#include <BECore/Animation/Lerp.h>
#include <BECore/Math/Angles.h>
#include <BECore/Particles/ParticleRandom.h>
#include <cmath>
#include <numbers>

namespace BECore {

    namespace {

        constexpr float kTwoPi = 2.0f * std::numbers::pi_v<float>;
        constexpr float kHalf = 0.5f;
        constexpr int kQuadVertices = 4;
        constexpr int kQuadIndices = 6;
        constexpr uint64_t kBurstSerialBit = 1ull << 63;  ///< burst particles draw from serials a looping particle number never reaches
        constexpr double kMaxScheduleCount = 1e15;        ///< the largest number of looping particles one play counts: far past anything a double of seconds reaches
        constexpr double kMaxFrameTicks = 1e15;           ///< a cap before the cast to an integer: far past `kMaxLifetime * kMaxFlipbookFps`
        constexpr Color kWhite{255, 255, 255, 255};

        float Unit(const ParticleEffect& effect, uint64_t serial, ParticleStream stream) {
            return ParticleRandom::Unit(effect.seed, serial, stream);
        }

        /// A value drawn in -1..1
        float Signed(const ParticleEffect& effect, uint64_t serial, ParticleStream stream) {
            return 2.0f * Unit(effect, serial, stream) - 1.0f;
        }

        float FiniteOrZero(float value) {
            return std::isfinite(value) ? value : 0.0f;
        }

        Rect SanitizeArea(const Rect& area) {
            return {FiniteOrZero(area.x), FiniteOrZero(area.y), FiniteOrZero(area.w), FiniteOrZero(area.h)};
        }

        unsigned char MultiplyChannel(unsigned char a, unsigned char b) {
            constexpr int kMax = 255;
            return static_cast<unsigned char>((a * b + kMax / 2) / kMax);
        }

        Color Multiply(Color a, Color b) {
            return {MultiplyChannel(a.r, b.r), MultiplyChannel(a.g, b.g), MultiplyChannel(a.b, b.b), MultiplyChannel(a.a, b.a)};
        }

        Vec2 PositionAt(const Particle& particle, double time, float gravityX, float gravityY) {
            const float age = static_cast<float>(time - particle.spawnTime);
            const float halfAgeSquared = kHalf * age * age;
            return {particle.originX + particle.velocityX * age + gravityX * halfAgeSquared, particle.originY + particle.velocityY * age + gravityY * halfAgeSquared};
        }

        struct UvRect {
            float u0 = 0.0f;
            float v0 = 0.0f;
            float u1 = 0.0f;
            float v1 = 0.0f;
        };

        /// The UVs of cell @p frame of the grid inside @p part; a single cell is @p part itself, with the same floats as no grid at all
        UvRect CellUv(const Rect& part, Vec2 textureSize, int32_t columns, int32_t rows, int32_t frame) {
            const float cellW = part.w / static_cast<float>(columns);
            const float cellH = part.h / static_cast<float>(rows);
            const float x = part.x + static_cast<float>(frame % columns) * cellW;
            const float y = part.y + static_cast<float>(frame / columns) * cellH;
            return {x / textureSize.x, y / textureSize.y, (x + cellW) / textureSize.x, (y + cellH) / textureSize.y};
        }

        /// The UVs of the flipbook's cell a particle of @p age shows; zeroes when the frame is untextured
        UvRect UvOf(const ParticleSimulation::GeometryFrame& frame, const Particle& particle, float age) {
            if (!frame.textured) {
                return {};
            }
            const ParticleFlipbook& flipbook = frame.effect.flipbook;
            const int32_t cell = ParticleSimulation::FrameOf(flipbook, age / particle.lifetime, age, particle.frameSeed);
            return CellUv(frame.part, frame.textureSize, flipbook.columns, flipbook.rows, cell);
        }

        /// A 2D birth in @p area
        void PlaceInArea(const ParticleEffect& effect, const Rect& area, uint64_t serial, float speed, Particle& particle) {
            const float angle = (effect.direction + (Unit(effect, serial, ParticleStream::Angle) - kHalf) * effect.spread) * kDegreesToRadians;
            particle.velocityX = speed * std::cos(angle);
            particle.velocityY = speed * std::sin(angle);

            const float centerX = area.x + kHalf * area.w;
            const float centerY = area.y + kHalf * area.h;
            const float shapeA = Unit(effect, serial, ParticleStream::ShapeA);
            const float shapeB = Unit(effect, serial, ParticleStream::ShapeB);
            switch (effect.shape) {
                case ParticleShape::Rect:
                    particle.originX = area.x + shapeA * area.w;
                    particle.originY = area.y + shapeB * area.h;
                    break;
                case ParticleShape::Circle: {
                    const float radius = effect.shapeRadius * std::sqrt(shapeA);  // uniform over the disc
                    particle.originX = centerX + radius * std::cos(kTwoPi * shapeB);
                    particle.originY = centerY + radius * std::sin(kTwoPi * shapeB);
                    break;
                }
                case ParticleShape::Point:
                default:
                    particle.originX = centerX;
                    particle.originY = centerY;
                    break;
            }
        }

        /// What a 3D birth takes from the emitter's matrix, worked out once for all the particles of a call
        struct EmitterSpace {
            Vec3 center;
            Vec3 sideX;   ///< the local X with the node's scale: one side of `Rect`
            Vec3 sideZ;   ///< and the other
            Vec3 axis;    ///< unit, the emitter's +Y
            Vec3 across;  ///< unit, square to the axis, along the local X
            Vec3 ahead;   ///< unit, square to both: the local +Z of an emitter that is not turned
        };

        Vec3 FiniteColumn(const Mat4& matrix, size_t column) {
            const Vec4 value = matrix.Column(column);
            return {FiniteOrZero(value.x), FiniteOrZero(value.y), FiniteOrZero(value.z)};
        }

        /// The unit part of @p wanted that is square to the unit @p axis; zero when there is none
        Vec3 SquareTo(const Vec3& axis, const Vec3& wanted) {
            return (wanted - axis * Dot(wanted, axis)).Normalized();
        }

        EmitterSpace MakeEmitterSpace(const Mat4& emitter) {
            EmitterSpace space;
            space.center = FiniteColumn(emitter, 3);
            space.sideX = FiniteColumn(emitter, 0);
            space.sideZ = FiniteColumn(emitter, 2);
            space.axis = FiniteColumn(emitter, 1).Normalized();
            if (space.axis == Vec3{}) {
                space.axis = {0.0f, 1.0f, 0.0f};
            }
            space.across = SquareTo(space.axis, space.sideX);
            if (space.across == Vec3{}) {
                // A zero scale leaves no local X to follow; the cone and the disc are round, so any square direction does
                space.across = SquareTo(space.axis, std::abs(space.axis.x) < kHalf ? Vec3{1.0f, 0.0f, 0.0f} : Vec3{0.0f, 0.0f, 1.0f});
            }
            space.ahead = Cross(space.across, space.axis);
            return space;
        }

        /// A 3D birth around @p space
        void PlaceInSpace(const ParticleEffect& effect, const EmitterSpace& space, uint64_t serial, float speed, Particle& particle) {
            // Uniform over the cap of the sphere: the drop from the axis is uniform, not the angle
            const float capDepth = 1.0f - std::cos(effect.spread * kHalf * kDegreesToRadians);
            const float depth = Unit(effect, serial, ParticleStream::Angle) * capDepth;
            const float sinTilt = std::sqrt(std::max(0.0f, depth * (2.0f - depth)));
            const float turn = kTwoPi * Unit(effect, serial, ParticleStream::Azimuth);
            const Vec3 sideways = space.across * std::cos(turn) + space.ahead * std::sin(turn);
            const Vec3 velocity = (space.axis * (1.0f - depth) + sideways * sinTilt) * speed;

            const float shapeA = Unit(effect, serial, ParticleStream::ShapeA);
            const float shapeB = Unit(effect, serial, ParticleStream::ShapeB);
            Vec3 origin = space.center;
            switch (effect.shape) {
                case ParticleShape::Rect:
                    origin = origin + space.sideX * (shapeA - kHalf) + space.sideZ * (shapeB - kHalf);
                    break;
                case ParticleShape::Circle: {
                    const float radius = effect.shapeRadius * std::sqrt(shapeA);  // uniform over the disc
                    origin = origin + space.across * (radius * std::cos(kTwoPi * shapeB)) + space.ahead * (radius * std::sin(kTwoPi * shapeB));
                    break;
                }
                case ParticleShape::Point:
                default:
                    break;
            }

            particle.originX = origin.x;
            particle.originY = origin.y;
            particle.originZ = origin.z;
            particle.velocityX = velocity.x;
            particle.velocityY = velocity.y;
            particle.velocityZ = velocity.z;
        }

        Vec3 PositionAt3D(const Particle& particle, double time, const Vec3& gravity) {
            const float age = static_cast<float>(time - particle.spawnTime);
            const Vec3 origin{particle.originX, particle.originY, particle.originZ};
            const Vec3 velocity{particle.velocityX, particle.velocityY, particle.velocityZ};
            return origin + velocity * age + gravity * (kHalf * age * age);
        }

        Vec3 GravityOf(const ParticleEffect& effect) {
            return {effect.gravityX, effect.gravityY, effect.gravityZ};
        }

        void WriteIndexPattern(Vector<int>& indices, size_t quads) {
            size_t quad = indices.size() / kQuadIndices;
            indices.resize(quads * kQuadIndices);
            for (; quad < quads; ++quad) {
                const int base = static_cast<int>(quad) * kQuadVertices;
                int* out = indices.data() + quad * kQuadIndices;
                out[0] = base;
                out[1] = base + 1;
                out[2] = base + 2;
                out[3] = base;
                out[4] = base + 2;
                out[5] = base + 3;
            }
        }

    }  // namespace

    void ParticleSimulation::Reserve(int32_t maxParticles) {
        const auto wanted = static_cast<size_t>(std::clamp(maxParticles, ParticleLimits::kMinParticles, ParticleLimits::kMaxParticles));
        if (_particles.capacity() < wanted) {
            _particles.reserve(wanted);
        }
    }

    void ParticleSimulation::Update(const ParticleEffect& effect, const Rect& area, float dt) {
        const ParticleEffect clean = effect.Sanitized();
        const Rect safeArea = SanitizeArea(area);
        Advance(clean, dt, [&](uint64_t serial, float speed, Particle& particle) { PlaceInArea(clean, safeArea, serial, speed, particle); });
    }

    void ParticleSimulation::Update(const ParticleEffect& effect, const Mat4& emitter, float dt) {
        const ParticleEffect clean = effect.Sanitized();
        const EmitterSpace space = MakeEmitterSpace(emitter);
        Advance(clean, dt, [&](uint64_t serial, float speed, Particle& particle) { PlaceInSpace(clean, space, serial, speed, particle); });
    }

    void ParticleSimulation::Advance(const ParticleEffect& effect, float dt, PlaceAtBirth place) {
        Reserve(effect.maxParticles);

        if (std::isfinite(dt) && dt > 0.0f) {
            _time += static_cast<double>(dt);
        }
        if (_time >= _nextDeath) {
            RemoveDead();
        }

        if (_playPending) {
            _playPending = false;
            if (!effect.looping) {
                SpawnBurst(effect, place, effect.burstCount, _playStart, kWhite);
            }
        }
        // Also a loop whose `looping` was written off while it played: nothing else would end it
        if (!effect.looping) {
            _emitting = false;
        } else if (_emitting) {
            SpawnLoopDue(effect, place);
        }
        if (_oneStep) {
            _oneStep = false;
            _emitting = false;
        }
    }

    void ParticleSimulation::Burst(const ParticleEffect& effect, Vec2 center, int32_t count, Color tint) {
        const ParticleEffect clean = effect.Sanitized();
        Reserve(clean.maxParticles);
        const Rect point{FiniteOrZero(center.x), FiniteOrZero(center.y), 0.0f, 0.0f};
        SpawnBurst(clean, [&](uint64_t serial, float speed, Particle& particle) { PlaceInArea(clean, point, serial, speed, particle); }, count, _time, tint);
    }

    void ParticleSimulation::Burst(const ParticleEffect& effect, const Mat4& emitter, int32_t count, Color tint) {
        const ParticleEffect clean = effect.Sanitized();
        Reserve(clean.maxParticles);
        const EmitterSpace space = MakeEmitterSpace(emitter);
        SpawnBurst(clean, [&](uint64_t serial, float speed, Particle& particle) { PlaceInSpace(clean, space, serial, speed, particle); }, count, _time, tint);
    }

    void ParticleSimulation::Play() {
        _playStart = _time;
        _loopSpawned = 0;
        _burstSerial = 0;
        _emitting = true;
        _playPending = true;
        _oneStep = false;
    }

    void ParticleSimulation::PlayOneStep() {
        Play();
        _oneStep = true;
    }

    void ParticleSimulation::Stop() {
        _emitting = false;
        _playPending = false;
        _oneStep = false;
    }

    void ParticleSimulation::Clear() {
        Stop();
        _particles.clear();
        _nextDeath = std::numeric_limits<double>::infinity();
        _dropped = 0;
    }

    void ParticleSimulation::Shift(const Vec3& offset) {
        for (Particle& particle : _particles) {
            particle.originX -= offset.x;
            particle.originY -= offset.y;
            particle.originZ -= offset.z;
        }
    }

    Vec2 ParticleSimulation::PositionOf(const Particle& particle, const ParticleEffect& effect) const {
        const ParticleEffect clean = effect.Sanitized();
        return PositionAt(particle, _time, clean.gravityX, clean.gravityY);
    }

    Vec3 ParticleSimulation::Position3DOf(const Particle& particle, const ParticleEffect& effect) const {
        return PositionAt3D(particle, _time, GravityOf(effect.Sanitized()));
    }

    int32_t ParticleSimulation::FrameOf(const ParticleFlipbook& flipbook, float progress, float age, float frameSeed) {
        const int64_t cells = static_cast<int64_t>(std::max(flipbook.columns, 1)) * std::max(flipbook.rows, 1);
        const int64_t count = flipbook.frames > 0 ? std::min<int64_t>(flipbook.frames, cells) : cells;

        int64_t frame = 0;
        if (flipbook.mode == ParticleFlipbookMode::Loop) {
            const double ticks = std::floor(static_cast<double>(FiniteOrZero(age)) * static_cast<double>(FiniteOrZero(flipbook.fps)));
            frame = static_cast<int64_t>(std::clamp(ticks, 0.0, kMaxFrameTicks));
        } else {
            const double scaled = std::floor(static_cast<double>(FiniteOrZero(progress)) * static_cast<double>(count));
            frame = static_cast<int64_t>(std::clamp(scaled, 0.0, static_cast<double>(count - 1)));
        }
        if (flipbook.randomStart) {
            const double seed = std::clamp(static_cast<double>(FiniteOrZero(frameSeed)), 0.0, 1.0);
            frame += std::min(static_cast<int64_t>(seed * static_cast<double>(count)), count - 1);
        }
        return static_cast<int32_t>(frame % count);
    }

    ParticleLook ParticleSimulation::SampleLook(const ParticleEffect& effect, float progress) {
        ParticleLook look;
        look.size = std::max(0.0f, Lerp(effect.size.from, effect.size.to, Ease(effect.size.ease, progress)));
        look.rotation = Lerp(effect.rotation.from, effect.rotation.to, Ease(effect.rotation.ease, progress));
        look.color = Lerp(effect.color.from, effect.color.to, Ease(effect.color.ease, progress));
        return look;
    }

    void ParticleSimulation::ReserveGeometry(int32_t maxParticles, Vector<GeometryVertex>& vertices, Vector<int>& indices) {
        const auto quads = static_cast<size_t>(std::clamp(maxParticles, ParticleLimits::kMinParticles, ParticleLimits::kMaxParticles));
        vertices.reserve(quads * kQuadVertices);
        indices.reserve(quads * kQuadIndices);
        WriteIndexPattern(indices, quads);
    }

    ParticleSimulation::GeometryFrame ParticleSimulation::PrepareGeometry(const ParticleEffect& effect, const Rect& source, Vec2 textureSize, Vector<GeometryVertex>& vertices,
                                                                          Vector<int>& indices) const {
        const size_t quads = _particles.size();
        vertices.resize(quads * kQuadVertices);
        if (indices.size() < quads * kQuadIndices) {
            WriteIndexPattern(indices, quads);
        }

        return MakeFrame(effect, source, textureSize);
    }

    ParticleSimulation::GeometryFrame ParticleSimulation::MakeFrame(const ParticleEffect& effect, const Rect& source, Vec2 textureSize) const {
        GeometryFrame frame;
        frame.effect = effect.Sanitized();
        frame.textureSize = textureSize;
        frame.textured = textureSize.x > 0.0f && textureSize.y > 0.0f;
        frame.part = source.IsEmpty() ? Rect(0.0f, 0.0f, textureSize.x, textureSize.y) : source;
        frame.time = _time;
        return frame;
    }

    void ParticleSimulation::BuildQuads(const GeometryFrame& frame, size_t begin, size_t end, GeometryVertex* vertices) const {
        const ParticleEffect& clean = frame.effect;
        const double time = frame.time;

        for (size_t i = begin; i < end; ++i) {
            const Particle& particle = _particles[i];
            const float age = static_cast<float>(time - particle.spawnTime);
            const ParticleLook look = SampleLook(clean, age / particle.lifetime);
            const Vec2 center = PositionAt(particle, time, clean.gravityX, clean.gravityY);
            const float half = kHalf * look.size * particle.sizeScale;
            const float angle = (look.rotation + particle.rotationOffset) * kDegreesToRadians;
            const float cosA = std::cos(angle);
            const float sinA = std::sin(angle);
            const Color color = Multiply(look.color, particle.tint);
            const UvRect uv = UvOf(frame, particle, age);

            const float cornerX[kQuadVertices] = {-half, half, half, -half};
            const float cornerY[kQuadVertices] = {-half, -half, half, half};
            const float cornerU[kQuadVertices] = {uv.u0, uv.u1, uv.u1, uv.u0};
            const float cornerV[kQuadVertices] = {uv.v0, uv.v0, uv.v1, uv.v1};
            GeometryVertex* out = vertices + i * kQuadVertices;
            for (int corner = 0; corner < kQuadVertices; ++corner) {
                out[corner].x = center.x + cornerX[corner] * cosA - cornerY[corner] * sinA;
                out[corner].y = center.y + cornerX[corner] * sinA + cornerY[corner] * cosA;
                out[corner].color = color;
                out[corner].u = cornerU[corner];
                out[corner].v = cornerV[corner];
            }
        }
    }

    size_t ParticleSimulation::BuildGeometry(const ParticleEffect& effect, const Rect& source, Vec2 textureSize, Vector<GeometryVertex>& vertices, Vector<int>& indices) const {
        const GeometryFrame frame = PrepareGeometry(effect, source, textureSize, vertices, indices);
        const size_t quads = _particles.size();
        BuildQuads(frame, 0, quads, vertices.data());
        return quads;
    }

    ParticleSimulation::GeometryFrame ParticleSimulation::PrepareBillboards(const ParticleEffect& effect, const Rect& source, Vec2 textureSize, Vector<Billboard>& billboards) const {
        billboards.resize(_particles.size());
        return MakeFrame(effect, source, textureSize);
    }

    void ParticleSimulation::BuildBillboardRange(const GeometryFrame& frame, size_t begin, size_t end, Billboard* billboards) const {
        const ParticleEffect& clean = frame.effect;
        const Vec3 gravity = GravityOf(clean);

        for (size_t i = begin; i < end; ++i) {
            const Particle& particle = _particles[i];
            const float age = static_cast<float>(frame.time - particle.spawnTime);
            const ParticleLook look = SampleLook(clean, age / particle.lifetime);
            const float side = look.size * particle.sizeScale;
            const UvRect uv = UvOf(frame, particle, age);

            Billboard& out = billboards[i];
            out.position = PositionAt3D(particle, frame.time, gravity);
            out.size = {side, side};
            out.rotation = look.rotation + particle.rotationOffset;
            out.color = Multiply(look.color, particle.tint);
            out.uvOffset = {uv.u0, uv.v0};
            out.uvSize = {uv.u1 - uv.u0, uv.v1 - uv.v0};
        }
    }

    size_t ParticleSimulation::BuildBillboards(const ParticleEffect& effect, const Rect& source, Vec2 textureSize, Vector<Billboard>& billboards) const {
        const GeometryFrame frame = PrepareBillboards(effect, source, textureSize, billboards);
        BuildBillboardRange(frame, 0, billboards.size(), billboards.data());
        return billboards.size();
    }

    void ParticleSimulation::Spawn(const ParticleEffect& effect, PlaceAtBirth place, uint64_t serial, double spawnTime, Color tint) {
        Particle particle;
        particle.spawnTime = spawnTime;
        particle.lifetime = Lerp(effect.lifetimeMin, effect.lifetimeMax, Unit(effect, serial, ParticleStream::Lifetime));
        const double death = spawnTime + static_cast<double>(particle.lifetime);
        if (death <= _time) {
            return;  // it would be dead by now (a long frame): never visible
        }
        if (_particles.size() >= static_cast<size_t>(effect.maxParticles)) {
            ++_dropped;
            return;
        }

        place(serial, Lerp(effect.speedMin, effect.speedMax, Unit(effect, serial, ParticleStream::Speed)), particle);

        particle.sizeScale = 1.0f + effect.sizeJitter * Signed(effect, serial, ParticleStream::SizeJitter);
        particle.rotationOffset = effect.rotationJitter * Signed(effect, serial, ParticleStream::RotationJitter);
        particle.frameSeed = Unit(effect, serial, ParticleStream::StartFrame);
        particle.tint = tint;

        _particles.push_back(particle);
        _nextDeath = std::min(_nextDeath, death);
    }

    void ParticleSimulation::SpawnBurst(const ParticleEffect& effect, PlaceAtBirth place, int32_t count, double spawnTime, Color tint) {
        if (count <= 0) {
            return;
        }
        const size_t limit = static_cast<size_t>(effect.maxParticles);
        const size_t room = limit > _particles.size() ? limit - _particles.size() : 0;
        const auto wanted = static_cast<size_t>(count);
        const size_t attempts = std::min(wanted, room);
        for (size_t i = 0; i < attempts; ++i) {
            Spawn(effect, place, kBurstSerialBit | _burstSerial++, spawnTime, tint);
        }
        _dropped += wanted - attempts;  // counted without a loop, so a hostile count costs nothing
    }

    void ParticleSimulation::SpawnLoopDue(const ParticleEffect& effect, PlaceAtBirth place) {
        if (effect.rate <= 0.0f) {
            return;
        }
        const double rate = static_cast<double>(effect.rate);
        const double elapsed = _time - _playStart;
        const auto due = static_cast<uint64_t>(std::clamp(std::floor(elapsed * rate), 0.0, kMaxScheduleCount));
        if (due <= _loopSpawned) {
            return;
        }

        // Numbers whose scheduled moment is further back than the longest life are dead already: skip them in one step
        const double oldestAlive = std::floor((elapsed - static_cast<double>(effect.lifetimeMax)) * rate);
        uint64_t next = _loopSpawned;
        if (oldestAlive > static_cast<double>(next)) {
            next = static_cast<uint64_t>(std::min(oldestAlive, kMaxScheduleCount));
        }
        const size_t limit = static_cast<size_t>(effect.maxParticles);
        for (; next < due; ++next) {
            if (_particles.size() >= limit) {
                _dropped += due - next;  // one step, not a loop over the rest: the lifetimes are not drawn, so the dead on arrival count too
                break;
            }
            Spawn(effect, place, next, _playStart + static_cast<double>(next + 1) / rate, kWhite);
        }
        _loopSpawned = due;
    }

    void ParticleSimulation::RemoveDead() {
        const double now = _time;
        const auto isDead = [now](const Particle& particle) { return now >= particle.spawnTime + static_cast<double>(particle.lifetime); };
        _particles.erase(eastl::remove_if(_particles.begin(), _particles.end(), isDead), _particles.end());
        _nextDeath = std::numeric_limits<double>::infinity();
        for (const Particle& particle : _particles) {
            _nextDeath = std::min(_nextDeath, particle.spawnTime + static_cast<double>(particle.lifetime));
        }
    }

}  // namespace BECore
