import shared.frame.globals;   // UBO klatki (macierze kamery)
import shared.sky.night_sky; // gwiazdy, droga mleczna, tarcza słońca (wspólne ze skydome)

// Niebo kosmosu: gwiazdy, droga mleczna i tarcza słońca - pełnoekranowy trójkąt za sceną.
// Wszystko jest funkcją kierunku patrzenia, więc nie ma żadnej geometrii "kopuły", w którą można by wlecieć.

struct PushConstants
{
    float4 sun;      // xyz - kierunek do słońca, w - promień kątowy tarczy [rad]
    float4 params;   // x - jasność gwiazd, y - jasność słońca (poświata), z - jasność drogi mlecznej
};
[[vk::push_constant]] ConstantBuffer<PushConstants> push;

struct VertexOutput
{
    float4 position : SV_Position;
    [[vk::location(0)]] float2 ndc : TEXCOORD0;
};

// Trójkąt na cały ekran na samym końcu zakresu głębokości - niebo liczy się tylko tam, gdzie nie ma planety ani statku.
VertexOutput vertexMain(uint vid : SV_VertexID)
{
    VertexOutput o;
    float2 uv = float2((vid << 1) & 2, vid & 2);
    o.ndc = uv * 2.0 - 1.0;
    o.position = float4(o.ndc, 1.0, 1.0);
    return o;
}

// Tło kosmosu: gwiazdy i droga mleczna w kierunku piksela (nightSky) plus tarcza słońca.
float4 fragmentMain(VertexOutput input) : SV_Target0
{
    // Kierunek patrzenia: punkt piksela na bliskiej płaszczyźnie minus kamera.
    float4 nearPoint = mul(invViewProj, float4(input.ndc, 0.0, 1.0));
    float3 dir = normalize(nearPoint.xyz / nearPoint.w - cameraPos.xyz);
    float pixel = length(fwidth(dir)) * 0.8;

    float3 c = nightSky(dir, pixel, push.params.x, push.params.z);
    c += sunDisc(dir, push.sun.xyz, push.sun.w) * push.params.y;
    // Bez obcinania do 1: tarcza słońca jest ok. 10x jaśniejsza od bieli - ma świecić na ekranie HDR
    // (na SDR i tak obcina ją przebieg końcowy). Wcześniejszy saturate gasił cały HDR w kosmosie.
    return float4(max(c, 0.0), 1.0);
}
