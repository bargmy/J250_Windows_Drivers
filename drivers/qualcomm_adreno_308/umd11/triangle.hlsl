struct V { float4 p : POSITION; float4 c : COLOR; };
struct O { float4 p : SV_Position; float4 c : COLOR; };
O VS(V v) { O o; o.p=v.p; o.c=v.c; return o; }
float4 PS(O i) : SV_Target { return i.c; }
