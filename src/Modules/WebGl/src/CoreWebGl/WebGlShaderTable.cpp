#include "WebGlShaderTable.h"

#include <glsl_draw2d_frag.h>
#include <glsl_draw2d_vert.h>
#include <glsl_empty_frag.h>
#include <glsl_imgui_frag.h>
#include <glsl_imgui_vert.h>
#include <glsl_lit3d_frag.h>
#include <glsl_lit3d_instanced_frag.h>
#include <glsl_lit3d_instanced_vert.h>
#include <glsl_lit3d_shadowed_frag.h>
#include <glsl_lit3d_shadowed_instanced_frag.h>
#include <glsl_lit3d_shadowed_instanced_vert.h>
#include <glsl_lit3d_shadowed_vert.h>
#include <glsl_lit3d_skinned_frag.h>
#include <glsl_lit3d_skinned_shadowed_frag.h>
#include <glsl_lit3d_skinned_shadowed_vert.h>
#include <glsl_lit3d_skinned_vert.h>
#include <glsl_lit3d_surface_instanced_frag.h>
#include <glsl_lit3d_surface_instanced_vert.h>
#include <glsl_lit3d_surface_shadowed_instanced_frag.h>
#include <glsl_lit3d_surface_shadowed_instanced_vert.h>
#include <glsl_lit3d_vert.h>
#include <glsl_shadow_depth3d_instanced_vert.h>
#include <glsl_shadow_depth3d_skinned_vert.h>
#include <glsl_shadow_depth3d_vert.h>

namespace BECore {

    namespace {

        template <size_t TSize>
        const char* Text(const uint8_t (&bytes)[TSize]) {
            return reinterpret_cast<const char*>(bytes);
        }

        Optional<WebGlShaderSources> FindSources(ShaderId id) {
            if (id == ShaderIds::draw2D) {
                return WebGlShaderSources{Text(kWebGlDraw2DVert), Text(kWebGlDraw2DFrag)};
            }
            if (id == ShaderIds::lit3D) {
                return WebGlShaderSources{Text(kWebGlLit3DVert), Text(kWebGlLit3DFrag)};
            }
            if (id == ShaderIds::lit3DShadowed) {
                return WebGlShaderSources{Text(kWebGlLit3DShadowedVert), Text(kWebGlLit3DShadowedFrag)};
            }
            if (id == ShaderIds::shadowDepth3D) {
                return WebGlShaderSources{Text(kWebGlShadowDepth3DVert), Text(kWebGlEmptyFrag)};
            }
            if (id == ShaderIds::lit3DInstanced) {
                return WebGlShaderSources{Text(kWebGlLit3DInstancedVert), Text(kWebGlLit3DInstancedFrag)};
            }
            if (id == ShaderIds::lit3DShadowedInstanced) {
                return WebGlShaderSources{Text(kWebGlLit3DShadowedInstancedVert), Text(kWebGlLit3DShadowedInstancedFrag)};
            }
            if (id == ShaderIds::lit3DSurfaceInstanced) {
                return WebGlShaderSources{Text(kWebGlLit3DSurfaceInstancedVert), Text(kWebGlLit3DSurfaceInstancedFrag)};
            }
            if (id == ShaderIds::lit3DSurfaceShadowedInstanced) {
                return WebGlShaderSources{Text(kWebGlLit3DSurfaceShadowedInstancedVert), Text(kWebGlLit3DSurfaceShadowedInstancedFrag)};
            }
            if (id == ShaderIds::lit3DSkinned) {
                return WebGlShaderSources{Text(kWebGlLit3DSkinnedVert), Text(kWebGlLit3DSkinnedFrag)};
            }
            if (id == ShaderIds::shadowDepth3DInstanced) {
                return WebGlShaderSources{Text(kWebGlShadowDepth3DInstancedVert), Text(kWebGlEmptyFrag)};
            }
            if (id == ShaderIds::lit3DSkinnedShadowed) {
                return WebGlShaderSources{Text(kWebGlLit3DSkinnedShadowedVert), Text(kWebGlLit3DSkinnedShadowedFrag)};
            }
            if (id == ShaderIds::shadowDepth3DSkinned) {
                return WebGlShaderSources{Text(kWebGlShadowDepth3DSkinnedVert), Text(kWebGlEmptyFrag)};
            }
            return {};
        }

    }  // namespace

    Optional<WebGlShader> FindWebGlShader(ShaderId id) {
        const Optional<ShaderInterface> declared = FindShaderInterface(id);
        const Optional<WebGlShaderSources> sources = FindSources(id);
        if (!declared || !sources) {
            return {};
        }
        return WebGlShader{*declared, *sources};
    }

    WebGlShaderSources GetWebGlImGuiShaderSources() {
        return {Text(kWebGlImGuiVert), Text(kWebGlImGuiFrag)};
    }

}  // namespace BECore
