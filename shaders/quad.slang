// M1 unlit PNC shader. Uniform offsets are explicit std140 facts.
struct GlobalUniforms
{
    float4x4 view_proj;       // offset 0, column-major, 64 bytes
    float4x4 light_vp;        // offset 64, column-major, 64 bytes
    float3 cam_pos;           // offset 128
    float cam_pos_pad;        // offset 140
    float3 light_dir;         // offset 144
    float light_dir_pad;      // offset 156
    float3 light_color;       // offset 160
    float light_color_pad;    // offset 172
    float3 ambient;           // offset 176
    float ambient_pad;        // offset 188
};

[vk::binding(0, 0)]
ConstantBuffer<GlobalUniforms> global;

struct PncInput
{
    float3 pos : POSITION;
    float3 nrm : NORMAL;
    float4 col : COLOR;
};

struct PncOutput
{
    float4 pos : SV_Position;
    float3 nrm : NORMAL;
    float4 col : COLOR;
};

[shader("vertex")]
PncOutput vertex_main(PncInput pnc)
{
    PncOutput output;
    output.pos = mul(global.view_proj, float4(pnc.pos, 1.0));
    output.nrm = pnc.nrm;
    output.col = pnc.col;
    return output;
}

[shader("fragment")]
float4 fragment_main(PncOutput pnc) : SV_Target
{
    return pnc.col;
}
