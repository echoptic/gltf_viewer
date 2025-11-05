[vk_binding(0, 1)]
cbuffer Uniforms
{
    float4x4 mvp;
    float4x4 model;
};

[vk_binding(0, 2)]
Sampler2D sampler;

struct VSInput
{
    [vk_location(0)]
    float3 position;
    [vk_location(1)]
    float3 normal;
    [vk_location(2)]
    float2 texcoord;
}

struct VSOutput
{
    float4 position : SV_Position;
    float3 normal;
    float2 texcoord;
}

[shader("vertex")]
VSOutput vs_main(VSInput input)
{
    VSOutput output;
    output.position = mul(mvp, float4(input.position, 1));
    output.normal = mul((float3x3)model, input.normal);
    output.texcoord = input.texcoord;

    return output;
}

[shader("fragment")]
float4 fs_main(VSOutput input) : SV_Target
{
    float3 normal = normalize(input.normal);
    float3 light_dir = normalize(float3(1));
    float diff = dot(normal, light_dir) * 0.5 + 0.5;

    float4 color = sampler.Sample(input.texcoord);

    return float4(color.rgb * diff, 1);
}
