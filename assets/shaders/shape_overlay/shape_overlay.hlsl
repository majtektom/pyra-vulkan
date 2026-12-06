// Kształty 2D nakładki (shape_overlay.h): wierzchołki są już w NDC; x texCoord to pozycja w poprzek linii (-1..1),
// y - połowa grubości linii w pikselach (0 = zwykły trójkąt, bez wygładzania brzegu).
struct VertexInput
{
    [[vk::location(0)]] float3 position : POSITION;
    [[vk::location(1)]] float2 edge : TEXCOORD0;
    [[vk::location(2)]] float4 color : COLOR;
};

struct VertexOutput
{
    float4 position : SV_Position;
    [[vk::location(0)]] float2 edge : TEXCOORD0;
    [[vk::location(1)]] float4 color : COLOR;
};

// Wierzchołki kształtów 2D są już w NDC (-1..1), shader tylko je przekazuje.
VertexOutput vertexMain(VertexInput input)
{
    VertexOutput o;
    o.position = float4(input.position, 1.0);
    o.edge = input.edge;
    o.color = input.color;
    return o;
}

// Wygładzanie krawędzi linii: edge.x = położenie w poprzek linii (-1..1), alfa maleje przy brzegu (edge.y = skala).
float4 fragmentMain(VertexOutput input) : SV_Target0
{
    float4 c = input.color;
    if (input.edge.y > 0.0) c.a *= saturate((1.0 - abs(input.edge.x)) * input.edge.y);
    return c;
}
