struct V {float4 pos:POSITION;float4 color:COLOR;float2 uv:TEXCOORD;};
struct P {float4 pos:SV_Position;float4 color:COLOR;float2 uv:TEXCOORD;};
P vs(V v){P p;p.pos=v.pos;p.color=v.color;p.uv=v.uv;return p;}
Texture2D image:register(t0);
SamplerState filter0:register(s0);
float4 ps(P p):SV_Target{return image.Sample(filter0,p.uv)*p.color;}
