#pragma once

// The part of the default look that Lambert's arithmetic leaves out. A surface of the default `Material` (metallic 0, roughness 1) shows a
// faint broad highlight of every light and a specular ambient term besides its diffuse (`PbrShading.h`). The pixel cases that work out a
// colour from `ambient + light * lambert` add what these give.

#include <BECore/Renderer/Render3D/Camera3D.h>
#include <BECore/Renderer/Render3D/PbrShading.h>
#include <BECore/Renderer/Render3D/Renderer3DConstants.h>
#include <cstdint>

namespace BECore::Tests::GpuLook {

    /// How far along +Z the camera of a hand-made frame stands, where the view matrix is the identity: far enough for every point of the output to
    /// see it along +Z within a thousandth
    inline constexpr float kFarCamera = 1000.0f;
    inline const Vec3 kToFarCamera{0.0f, 0.0f, 1.0f};

    /// The unit vector from the plane `dot(planeNormal, point) = planeOffset` to the camera, along the ray through the middle of pixel (@p x, @p y)
    /// of a picture of @p width by @p height
    inline Vec3 ToViewerAtPixel(const Camera3D& camera, uint32_t width, uint32_t height, uint32_t x, uint32_t y, const Vec3& planeNormal, float planeOffset) {
        const Vec2 middle{(static_cast<float>(x) + 0.5f) / static_cast<float>(width) * 2.0f - 1.0f, 1.0f - (static_cast<float>(y) + 0.5f) / static_cast<float>(height) * 2.0f};
        const Ray3 ray = camera.MakeRay(middle, static_cast<float>(width) / static_cast<float>(height));
        const Vec3 point = ray.origin + ray.direction * ((planeOffset - Dot(ray.origin, planeNormal)) / Dot(ray.direction, planeNormal));
        return (camera.position - point).Normalized();
    }

    /// What the ambient light of radiance 1 gives the default material beyond its albedo; equal in every channel (a dielectric's F0 is grey)
    inline float AmbientSpecular(const Vec3& normal, const Vec3& toViewer) {
        return PbrAmbientResponse(PbrSurface{}, normal, toViewer).x - 1.0f;
    }

    /// What one light of radiance 1 gives the default material beyond its albedo times `NL`
    inline float LightSpecular(const Vec3& normal, const Vec3& toViewer, const Vec3& toLight) {
        return PbrLightResponse(PbrSurface{}, normal, toViewer, toLight).x - LambertTerm(normal, toLight);
    }

    /// What an ambient light of radiance @p ambient, a light of radiance @p light (its shadow share is in it) and nothing else add to a white
    /// surface
    inline float Specular(float ambient, float light, const Vec3& normal, const Vec3& toViewer, const Vec3& toLight) {
        return ambient * AmbientSpecular(normal, toViewer) + light * LightSpecular(normal, toViewer, toLight);
    }

}  // namespace BECore::Tests::GpuLook
