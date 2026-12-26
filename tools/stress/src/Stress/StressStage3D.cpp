#include "StressStage3D.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Renderer/Render3D/MeshData.h>
#include <BECore/Time/Time.h>
#include <Events/ApplicationEvents.h>
#include <Stress/StressNames.h>
#include <Stress/StressPost.h>

namespace BECore::Stress {

    namespace {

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

    }  // namespace

    StressStage3D::~StressStage3D() {
        Release();  // an owner removed while the app runs: frames in flight may still use the texture
    }

    void StressStage3D::ReleaseAtCleanUp() {
        Subscribe<ApplicationEvents::ApplicationCleanUpEvent, &StressStage3D::OnApplicationCleanUp>(this);
    }

    IRenderer* StressStage3D::Prepare() {
        const IntrusivePtr<IRenderer>& renderer = CoreManager::GetRenderer();
        if (_cleanedUp || !renderer || renderer->GetOutputWidth() < 1.0f || renderer->GetOutputHeight() < 1.0f) {
            return nullptr;
        }
        if (renderer->GetId() != _rendererId) {
            Release();
            _rendererId = renderer->GetId();
            Make(*renderer);
        }
        return _mesh ? renderer.Get() : nullptr;
    }

    void StressStage3D::Make(IRenderer& renderer) {
        const std::expected<IGpuDevice*, String> device = RequireGpuDevice(renderer);
        if (!device) {
            LOG_ERROR("{}: cannot draw in 3D: {}", _owner, renderer.GetNoGpuDeviceReason());
            return;
        }
        const Vector<uint8_t> pixels = MakeCheckerPixels();
        IntrusivePtr<ITexture> checker = renderer.CreateTexture(pixels.data(), kCheckerSide, kCheckerSide);
        IntrusivePtr<Mesh> mesh = Mesh::Create(**device, MakeUnitCube(), StressNames::cube);
        if (!checker || !mesh) {
            LOG_ERROR("{}: cannot draw in 3D: the renderer did not make the texture or the mesh of the cube", _owner);
            return;
        }
        _checker = std::move(checker);
        _mesh = std::move(mesh);
    }

    void StressStage3D::ApplyPost(const StressPost& post) {
        _scene.post = MakePostSettings(post);
        _scene.screenReflections = MakeScreenReflectionSettings(post);
        if (!post.lut) {
            return;
        }
        const IntrusivePtr<IRenderer>& renderer = CoreManager::GetRenderer();
        if (!_lut && renderer) {
            const Vector<uint8_t> pixels = MakeLutPixels();
            _lut = renderer->CreateDataTexture(pixels.data(), kStressLutSize * kStressLutSize, kStressLutSize);
            if (!_lut) {
                LOG_ERROR("{}: the renderer did not make the colour table, so the grade is left out", _owner);
            }
        }
        _scene.post.ldr.grade.lut = _lut;
    }

    void StressStage3D::Render(IRenderer& renderer, PoolString passName) {
        PassDesc pass;
        pass.colorLoadOp = PassLoadOp::Load;  // over what the frame starts with and what the nodes before drew; a scaled or tonemapped picture replaces it
        pass.debugName = passName;
        // The game's frame is the moment drawn, as in a scene: a picture drawn again while the clock stands has the same bytes
        _scene.temporal.frame = CoreManager::GetTime().GetFrameCount();
        _scene.temporal.seconds = CoreManager::GetTime().GetTotalTime();
        if (const std::expected<void, String> drawn = _renderer3D.Render(renderer, _scene, pass); !drawn) {
            LOG_ERROR("{}: cannot draw in 3D: {}", _owner, drawn.error());
            Release();  // the renderer's id is kept, so it is not tried again
        }
    }

    void StressStage3D::Release() {
        if (!_mesh) {
            return;  // nothing was made, or it is gone already
        }
        if (const IntrusivePtr<IRenderer>& renderer = CoreManager::GetRenderer()) {
            renderer->WaitIdle();
        }
        _scene.instances.clear();
        _scene.decals.clear();  // their materials hold textures of the renderer
        _mesh = {};
        _checker = {};
        _lut = {};
        _scene.post.ldr.grade.lut = {};
        _renderer3D.Reset();
    }

    void StressStage3D::OnApplicationCleanUp() {
        Release();
        _cleanedUp = true;
    }

}  // namespace BECore::Stress
