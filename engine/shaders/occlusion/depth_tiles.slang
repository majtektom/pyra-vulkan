// depth_tiles.slang - najdalsza i najbliższa głębokość w kaflach 16 x 16 pikseli (test zasłonięcia na CPU,
// engine/render/hiz_occlusion.h). Jeden wątek = jeden kafel: 64 odczyty Gather (każdy daje kwadrat 2 x 2 pikseli) i zwykłe
// min/max w rejestrach. Dawniej jeden wątek = jeden piksel, a wynik grupy zbierały operacje atomowe na pamięci wspólnej -
// na Intelu Gen9 wątki kafla czekały w nich na siebie.

struct DepthTilesPush
{
    uint2 screenSize;   // rozmiar obrazu głębokości w pikselach
    uint2 tiles;        // liczba kafli w poziomie i w pionie
};
[[vk::push_constant]] ConstantBuffer<DepthTilesPush> push;

[[vk::binding(0, 0)]] Texture2D<float> sceneDepth;
[[vk::binding(0, 0)]] SamplerState depthSampler;
// Na kafel dwie liczby: [0] najdalsza głębokość, [1] najbliższa. CPU czyta ten bufor bezpośrednio.
[[vk::binding(1, 0)]] RWStructuredBuffer<float> tileDepth;

static const uint kTilePixels = 16;

// Kafel głębokości: najbliższa i najdalsza głębokość jego pikseli. CPU sprawdza potem obiekty z tymi kaflami (test zasłonięcia).
[numthreads(8, 8, 1)]
void main(uint3 tile : SV_DispatchThreadID)
{
    if (any(tile.xy >= push.tiles)) return;
    const float2 texel = 1.0 / float2(push.screenSize);
    const float2 origin = float2(tile.xy * kTilePixels) + 1.0;   // róg wspólny pikseli (0,0)..(1,1) kafla
    float farthest = 0.0;
    float nearest = 1.0;
    for (uint i = 0; i < 64; ++i)
    {
        // Ostatni rząd kafli wystaje za ekran - sampler zatrzymuje się na brzegowym pikselu, który i tak należy do kafla.
        const float4 d = sceneDepth.Gather(depthSampler, (origin + float2(i & 7u, i >> 3u) * 2.0) * texel);
        const float2 hi = max(d.xy, d.zw);
        const float2 lo = min(d.xy, d.zw);
        farthest = max(farthest, max(hi.x, hi.y));
        nearest = min(nearest, min(lo.x, lo.y));
    }
    const uint index = (tile.y * push.tiles.x + tile.x) * 2;
    tileDepth[index + 0] = farthest;
    tileDepth[index + 1] = nearest;
}
