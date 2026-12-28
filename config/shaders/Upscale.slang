// The last pass of a scaled 3D picture (the ShaderId "Upscale", UpscalePass): a full-screen triangle that reads the finished picture at
// texture slot 0 and stretches it over the output with the sampler's linear filter. The source is 8-bit sRGB, which the sampler decodes, and
// the output target encodes on write, so the values here are linear. Alpha is 1: the pipeline blends by it, and the picture replaces.

#include "ShaderBindings.slangh"
#include "FullScreen.slangh"

BAGI_TEXTURE(0) Sampler2D source;

[shader("fragment")]
float4 fsMain(VertexOutput input) : SV_Target {
    return float4(source.Sample(input.uv).rgb, 1.0);
}
