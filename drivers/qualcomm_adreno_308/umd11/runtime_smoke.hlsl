// SPDX-License-Identifier: MIT
// Compile with Microsoft SDK fxc:
// fxc /nologo /T vs_4_0_level_9_1 /E SmokeVS /Fo runtime_smoke_vs.cso runtime_smoke.hlsl
// fxc /nologo /T ps_4_0_level_9_1 /E SmokePS /Fo runtime_smoke_ps.cso runtime_smoke.hlsl
cbuffer SmokeParams : register(b0) {
    float4 scaleOffset;
    float4 tint;
};
struct VertexInput { float4 position : POSITION; float4 color : COLOR0; };
struct Varying { float4 position : SV_Position; float4 color : COLOR0; };
Varying SmokeVS(VertexInput input)
{
    Varying output;
    output.position = float4(input.position.xy * scaleOffset.xy + scaleOffset.zw, input.position.z, input.position.w);
    output.color = input.color * tint;
    return output;
}
float4 SmokePS(Varying input) : SV_Target { return saturate(input.color * float4(1.0f, 1.0f, 1.0f, 1.0f)); }
