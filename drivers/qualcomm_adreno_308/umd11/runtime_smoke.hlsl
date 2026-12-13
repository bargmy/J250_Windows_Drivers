// SPDX-License-Identifier: MIT
// Compile on the development PC with the original Microsoft SDK fxc:
// fxc /nologo /T vs_4_0_level_9_1 /E SmokeVS /Fo runtime_smoke_vs.cso runtime_smoke.hlsl
// fxc /nologo /T ps_4_0_level_9_1 /E SmokePS /Fo runtime_smoke_ps.cso runtime_smoke.hlsl
struct VertexInput { float4 position : POSITION; float4 color : COLOR0; };
struct Varying { float4 position : SV_Position; float4 color : COLOR0; };
Varying SmokeVS(VertexInput input)
{
    Varying output;
    output.position = input.position;
    output.color = input.color;
    return output;
}
float4 SmokePS(Varying input) : SV_Target { return input.color; }
