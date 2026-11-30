#include "StressCubeComponent.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Renderer/Render3D/MeshData.h>
#include <BECore/Time/Time.h>
#include <Events/ApplicationEvents.h>
#include <Generated/StressCubeComponent.gen.hpp>
#include <Stress/StressGame.h>
#include <Stress/StressNames.h>
#include <numbers>

namespace BECore::Stress {

    namespace {

        constexpr float kCubeSide = 1.8f;
        constexpr float kCameraDistance = 4.0f;
        constexpr float kTiltRadians = 0.5f;  // towards the camera, so that the top shows too
        constexpr double kTurnRadiansPerSecond = 0.8;
        constexpr double kFullTurnRadians = 2.0 * std::numbers::pi;

        constexpr uint32_t kCheckerSide = 64;
        constexpr uint32_t kCheckerCell = 8;
        constexpr uint32_t kBytesPerPixel = 4;
        constexpr Color kCheckerLight{235, 235, 225, 255};
        constexpr Color kCheckerDark{220, 130, 40, 255};

        Vector<uint8_t> MakeCheckerPixels() {
            Vector<uint8_t> pixels;
            pixels.reserve(kCheckerSide * kCheckerSide * kBytesPerPixel);
            for (uint32_t y = 0; y < kCheckerSide; ++y) {
                for (uint32_t x = 0; x < kCheckerSide; ++x) {
                    const Color& color = (x / kCheckerCell + y / kCheckerCell) % 2 == 0 ? kCheckerLight : kCheckerDark;
                    pixels.push_back(color.r);
                    pixels.push_back(color.g);
                    pixels.push_back(color.b);
                    pixels.push_back(color.a);
                }
            }
            return pixels;
        }

        /// The cube @p seconds of game time after the start
        Mat4 CubeModel(double seconds) {
            // Cut to one turn in double: a float of the whole angle would move in steps after hours of play
            const float angle = static_cast<float>(std::fmod(seconds * kTurnRadiansPerSecond, kFullTurnRadians));
            return Mat4::RotationX(kTiltRadians) * Mat4::RotationY(angle) * Mat4::Scale(Vec3{kCubeSide, kCubeSide, kCubeSide});
        }

    }  // namespace

    StressCubeComponent::~StressCubeComponent() {
        Release();  // a node removed while the app runs: frames in flight may still use the texture
    }

    void StressCubeComponent::OnAttached() {
        // Subscribed after the renderer's own handler, so it runs before the renderer destroys its device (RenderProbeComponent does the same)
        Subscribe<ApplicationEvents::ApplicationCleanUpEvent, &StressCubeComponent::OnApplicationCleanUp>(this);
    }

    void StressCubeComponent::OnDraw() {
        const IntrusivePtr<IRenderer>& renderer = CoreManager::GetRenderer();
        if (_cleanedUp || StressGame::GetActive() == nullptr || !renderer || renderer->GetOutputWidth() < 1.0f || renderer->GetOutputHeight() < 1.0f) {
            return;
        }
        if (renderer->GetId() != _rendererId) {
            Release();
            _rendererId = renderer->GetId();
            if (!Prepare(*renderer)) {
                return;
            }
        }
        if (_scene.instances.empty()) {
            return;
        }

        _scene.instances.front().model = CubeModel(CoreManager::GetTime().GetTotalTime());
        PassDesc pass;
        pass.colorLoadOp = PassLoadOp::Load;  // over what the frame starts with and what the nodes before drew
        pass.debugName = StressNames::cube;
        if (const std::expected<void, String> drawn = _renderer3D.Render(*renderer, _scene, pass); !drawn) {
            LOG_ERROR("StressCubeComponent: cannot draw in 3D: {}", drawn.error());
            Release();  // the renderer's id is kept, so it is not tried again
        }
    }

    bool StressCubeComponent::Prepare(IRenderer& renderer) {
        const std::expected<IGpuDevice*, String> device = RequireGpuDevice(renderer);
        if (!device) {
            LOG_ERROR("StressCubeComponent: cannot draw in 3D: {}", device.error());
            return false;
        }
        const Vector<uint8_t> pixels = MakeCheckerPixels();
        IntrusivePtr<ITexture> texture = renderer.CreateTexture(pixels.data(), kCheckerSide, kCheckerSide);
        IntrusivePtr<Mesh> mesh = Mesh::Create(**device, MakeUnitCube(), StressNames::cube);
        if (!texture || !mesh) {
            LOG_ERROR("StressCubeComponent: cannot draw in 3D: the renderer did not make the texture or the mesh of the cube");
            return false;
        }

        _mesh = std::move(mesh);
        _scene.camera.position = Vec3{0.0f, 0.0f, kCameraDistance};
        _scene.instances.push_back(MeshInstance{.mesh = _mesh.Get(), .material = Material{.texture = std::move(texture)}});
        return true;
    }

    void StressCubeComponent::Release() {
        if (!_mesh) {
            return;  // nothing was made, or it is gone already
        }
        if (const IntrusivePtr<IRenderer>& renderer = CoreManager::GetRenderer()) {
            renderer->WaitIdle();
        }
        _scene.instances.clear();
        _mesh = {};
        _renderer3D.Reset();
    }

    void StressCubeComponent::OnApplicationCleanUp() {
        Release();
        _cleanedUp = true;
    }

}  // namespace BECore::Stress
