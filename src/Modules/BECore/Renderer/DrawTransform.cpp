#include <BECore/Renderer/DrawTransform.h>
#include <BECore/Renderer/ITexture.h>
#include <cmath>
#include <numbers>

namespace BECore {

    namespace {
        constexpr float kDegreesToRadians = std::numbers::pi_v<float> / 180.0f;
    }  // namespace

    Array<Vec2, 4> MakeTransformedQuad(const Rect& rect, const DrawTransform& transform) {
        const float radians = transform.rotation * kDegreesToRadians;
        const float cosine = std::cos(radians);
        const float sine = std::sin(radians);

        // x grows right and y grows down, so this matrix turns clockwise on the screen
        auto turn = [&](float x, float y) {
            const float dx = x - transform.pivotX;
            const float dy = y - transform.pivotY;
            return Vec2{transform.pivotX + dx * cosine - dy * sine, transform.pivotY + dx * sine + dy * cosine};
        };

        return {turn(rect.x, rect.y), turn(rect.x + rect.w, rect.y), turn(rect.x, rect.y + rect.h), turn(rect.x + rect.w, rect.y + rect.h)};
    }

    Optional<Array<Vec2, 4>> MakeQuadUvs(const ITexture& texture, const Rect* srcRect, bool flipX, bool flipY) {
        const float textureWidth = texture.GetWidth();
        const float textureHeight = texture.GetHeight();
        if (textureWidth <= 0.0f || textureHeight <= 0.0f) {
            return std::nullopt;
        }
        float u0 = 0.0f;
        float v0 = 0.0f;
        float u1 = 1.0f;
        float v1 = 1.0f;
        if (srcRect && !srcRect->IsEmpty()) {
            u0 = srcRect->x / textureWidth;
            v0 = srcRect->y / textureHeight;
            u1 = (srcRect->x + srcRect->w) / textureWidth;
            v1 = (srcRect->y + srcRect->h) / textureHeight;
        }
        if (flipX) {
            std::swap(u0, u1);
        }
        if (flipY) {
            std::swap(v0, v1);
        }
        return Array<Vec2, 4>{Vec2{u0, v0}, Vec2{u1, v0}, Vec2{u0, v1}, Vec2{u1, v1}};
    }

}  // namespace BECore
