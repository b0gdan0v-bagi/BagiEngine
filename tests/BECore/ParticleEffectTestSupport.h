#pragma once

#include <BECore/Format/Format.h>
#include <BECore/Particles/ParticleEffect.h>
#include <BECore/Reflection/NullPropertyVisitor.h>
#include <BECore/Types/Types.h>
#include <Common/Printers.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    /// Every field away from its default
    inline ParticleEffect MakeChangedEffect() {
        ParticleEffect effect;
        effect.looping = true;
        effect.rate = 45.5f;
        effect.burstCount = 7;
        effect.maxParticles = 512;
        effect.seed = 987654321u;
        effect.lifetimeMin = 0.25f;
        effect.lifetimeMax = 1.75f;
        effect.shape = ParticleShape::Circle;
        effect.shapeRadius = 12.5f;
        effect.speedMin = 10.0f;
        effect.speedMax = 250.0f;
        effect.direction = 270.0f;
        effect.spread = 45.0f;
        effect.gravityX = -3.5f;
        effect.gravityY = 400.0f;
        effect.gravityZ = 9.5f;
        effect.size = ParticleCurve(16.0f, 2.0f, EaseType::QuadOut);
        effect.sizeJitter = 0.25f;
        effect.rotation = ParticleCurve(-90.0f, 180.0f, EaseType::SineInOut);
        effect.rotationJitter = 30.0f;
        effect.color.from = Color(250, 200, 50, 220);
        effect.color.to = Color(200, 20, 10, 30);
        effect.color.ease = EaseType::CubicIn;
        effect.spriteId = "Spark"_intern;
        effect.texturePath = "assets/spark.png"_intern;
        effect.flipbook.columns = 4;
        effect.flipbook.rows = 2;
        effect.flipbook.frames = 7;
        effect.flipbook.mode = ParticleFlipbookMode::Loop;
        effect.flipbook.fps = 24.0f;
        effect.flipbook.randomStart = true;
        effect.blend = BlendMode::Add;
        effect.frameClass = ParticleFrameClass::DecorativeLoop;
        return effect;
    }

    /// One value the reflection gives: a float is kept as a number, to be compared with float accuracy, everything else as text
    struct EffectLeaf {
        String path;
        String text;
        Optional<float> number;
    };

    /// Keeps every value of a visit under its path, hidden fields included
    class EffectLeafRecorder : public NullPropertyVisitor {
    public:
        bool Visit(StringView name, bool& value) override {
            return Note(name, "{}"_format(value));
        }
        bool Visit(StringView name, int8_t& value) override {
            return Note(name, "{}"_format(value));
        }
        bool Visit(StringView name, uint8_t& value) override {
            return Note(name, "{}"_format(value));
        }
        bool Visit(StringView name, int16_t& value) override {
            return Note(name, "{}"_format(value));
        }
        bool Visit(StringView name, uint16_t& value) override {
            return Note(name, "{}"_format(value));
        }
        bool Visit(StringView name, int32_t& value) override {
            return Note(name, "{}"_format(value));
        }
        bool Visit(StringView name, uint32_t& value) override {
            return Note(name, "{}"_format(value));
        }
        bool Visit(StringView name, int64_t& value) override {
            return Note(name, "{}"_format(value));
        }
        bool Visit(StringView name, uint64_t& value) override {
            return Note(name, "{}"_format(value));
        }
        bool Visit(StringView name, float& value) override {
            Note(name, {});
            _leaves.back().number = value;
            return false;
        }
        bool Visit(StringView name, double& value) override {
            return Note(name, "{}"_format(value));
        }
        bool Visit(StringView name, PoolString& value) override {
            return Note(name, value.CStr());
        }
        bool Visit(StringView name, String& value) override {
            return Note(name, value);
        }
        bool VisitEnum(StringView name, const StringView* enumNames, size_t, size_t& selectedIndex) override {
            const StringView selected = enumNames[selectedIndex];
            return Note(name, String(selected.data(), selected.size()));
        }
        bool BeginCompound(StringView name) override {
            _groups.push_back(String(name.data(), name.size()));
            return true;
        }
        void EndCompound() override {
            _groups.pop_back();
        }
        bool ShowsHidden() const override {
            return true;
        }

        [[nodiscard]] Vector<EffectLeaf> Take() {
            return eastl::move(_leaves);
        }

    private:
        bool Note(StringView name, String text) {
            String path;
            for (const String& group : _groups) {
                path += group;
                path += '.';
            }
            path.append(name.data(), name.size());
            _leaves.push_back({eastl::move(path), eastl::move(text), {}});
            return false;
        }

        Vector<String> _groups;
        Vector<EffectLeaf> _leaves;
    };

    inline Vector<EffectLeaf> LeavesOf(const ParticleEffect& effect) {
        ParticleEffect visited = effect;
        EffectLeafRecorder recorder;
        visited.AcceptPropertyVisitor(recorder);
        return recorder.Take();
    }

    /// Compares every value the reflection gives, so a new field is compared without being listed here
    inline void ExpectEffectEq(const ParticleEffect& actual, const ParticleEffect& expected) {
        const Vector<EffectLeaf> left = LeavesOf(actual);
        const Vector<EffectLeaf> right = LeavesOf(expected);
        ASSERT_EQ(left.size(), right.size());
        for (size_t i = 0; i < left.size(); ++i) {
            ASSERT_EQ(left[i].path, right[i].path);
            if (right[i].number) {
                ASSERT_TRUE(left[i].number.has_value()) << right[i].path.c_str();
                EXPECT_FLOAT_EQ(*left[i].number, *right[i].number) << right[i].path.c_str();
            } else {
                EXPECT_EQ(left[i].text, right[i].text) << right[i].path.c_str();
            }
        }
    }

}  // namespace BECore::Tests
