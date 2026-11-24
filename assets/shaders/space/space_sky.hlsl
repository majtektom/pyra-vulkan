#include "shared/globals.hlsl"   // UBO klatki (macierze kamery)

// Niebo kosmosu: gwiazdy, droga mleczna i tarcza słońca - pełnoekranowy trójkąt rysowany PRZED sceną.
// Wszystko jest funkcją kierunku patrzenia, więc nie ma żadnej geometrii "kopuły", w którą można by wlecieć.

[[vk::push_constant]] cbuffer PushConstants
{
    float4 sun;      // xyz - kierunek do słońca, w - promień kątowy tarczy [rad]
    float4 params;   // x - jasność gwiazd, y - jasność słońca (poświata), z - jasność drogi mlecznej
};

struct VertexOutput
{
    float4 position : SV_Position;
    [[vk::location(0)]] float2 ndc : TEXCOORD0;
};

VertexOutput vertexMain(uint vid : SV_VertexID)
{
    VertexOutput o;
    float2 uv = float2((vid << 1) & 2, vid & 2);
    o.ndc = uv * 2.0 - 1.0;
    o.position = float4(o.ndc, 0.0, 1.0);
    return o;
}

float hash13(float3 p)
{
    p = frac(p * 0.1031);
    p += dot(p, p.zyx + 31.32);
    return frac((p.x + p.y) * p.z);
}

float noise3(float3 p)
{
    float3 i = floor(p), f = frac(p);
    f = f * f * (3.0 - 2.0 * f);
    float n00 = lerp(hash13(i), hash13(i + float3(1, 0, 0)), f.x);
    float n10 = lerp(hash13(i + float3(0, 1, 0)), hash13(i + float3(1, 1, 0)), f.x);
    float n01 = lerp(hash13(i + float3(0, 0, 1)), hash13(i + float3(1, 0, 1)), f.x);
    float n11 = lerp(hash13(i + float3(0, 1, 1)), hash13(i + float3(1, 1, 1)), f.x);
    return lerp(lerp(n00, n10, f.y), lerp(n01, n11, f.y), f.z);
}

float fbm(float3 p)
{
    float s = 0.0, a = 0.5;
    for (int i = 0; i < 5; ++i) { s += noise3(p) * a; p = p * 2.03 + 7.1; a *= 0.5; }
    return s;
}

// Jedna warstwa gwiazd: kierunek rzutujemy na ścianę sześcianu i dzielimy na komórki; w części komórek świeci punkt.
// Wielkość punktu dopasowana do piksela, żeby gwiazdy nie migotały przy obrocie kamery.
float3 starLayer(float3 dir, float cells, float chance, float pixel)
{
    float3 a = abs(dir);
    float2 uv;
    float face;
    if (a.x > a.y && a.x > a.z) { uv = dir.yz / a.x; face = dir.x > 0 ? 1 : 2; }
    else if (a.y > a.z)         { uv = dir.xz / a.y; face = dir.y > 0 ? 3 : 4; }
    else                        { uv = dir.xy / a.z; face = dir.z > 0 ? 5 : 6; }
    float2 g = (uv * 0.5 + 0.5) * cells;
    float2 cell = floor(g);
    float h = hash13(float3(cell, face * 17.0 + cells));
    if (h > chance) return float3(0, 0, 0);
    float2 center = cell + 0.2 + 0.6 * float2(hash13(float3(cell, face + 3.7)), hash13(float3(cell, face + 9.1)));
    float d = length(g - center) / cells * 2.0;
    float brightness = pow(hash13(float3(cell, face + 21.0)), 3.0);
    float size = pixel * (0.75 + 0.9 * brightness);
    float s = exp(-d * d / (size * size)) * (0.25 + 1.3 * brightness);
    float temp = hash13(float3(cell, face + 44.0));
    float3 tint = lerp(float3(1.0, 0.82, 0.62), float3(0.70, 0.82, 1.0), temp);
    return s * lerp(float3(1, 1, 1), tint, 0.75);
}

float4 fragmentMain(VertexOutput input) : SV_Target0
{
    // Kierunek patrzenia: punkt piksela na bliskiej płaszczyźnie minus kamera.
    float4 nearPoint = mul(invViewProj, float4(input.ndc, 0.0, 1.0));
    float3 dir = normalize(nearPoint.xyz / nearPoint.w - cameraPos.xyz);
    float pixel = length(fwidth(dir)) * 0.8;

    float3 c = float3(0.0, 0.0, 0.0);
    c += starLayer(dir, 42.0, 0.10, pixel * 1.25) * 0.9;
    c += starLayer(dir, 110.0, 0.12, pixel * 0.95) * 0.30;
    c += starLayer(dir, 260.0, 0.14, pixel * 0.85) * 0.09;

    // Droga mleczna: pas wokół pochylonego koła wielkiego, z ciemnymi smugami pyłu.
    float3 pole = normalize(float3(0.35, 0.80, -0.48));
    float band = exp(-pow(dot(dir, pole) * 3.4, 2.0));
    float clouds = fbm(dir * 5.0 + 3.0);
    float dust = smoothstep(0.42, 0.68, fbm(dir * 8.5 + 11.0));
    float3 milky = lerp(float3(0.42, 0.46, 0.62), float3(0.75, 0.62, 0.52), clouds);
    c += milky * band * (0.012 + 0.10 * clouds * clouds) * (1.0 - 0.75 * dust) * params.z;
    c *= params.x;

    // Słońce: jasna tarcza z miękkim brzegiem i poświatą.
    float cosA = dot(dir, sun.xyz);
    float ang = acos(clamp(cosA, -1.0, 1.0));
    float disc = 1.0 - smoothstep(sun.w * 0.92, sun.w * 1.05, ang);
    float glow = 0.55 * exp(-ang / (sun.w * 1.6)) + 0.16 * exp(-ang * 7.0);
    c += (disc * float3(1.6, 1.5, 1.3) + glow * float3(1.0, 0.85, 0.6)) * params.y;
    return float4(saturate(c), 1.0);
}
