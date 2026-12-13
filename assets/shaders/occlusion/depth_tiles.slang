// depth_tiles.slang - najdalsza i najbliższa głębokość w kaflach 16 x 16 pikseli (test zasłonięcia na CPU,
// engine/render/hiz_occlusion.h). Jedna grupa wątków = jeden kafel, jeden wątek = jeden piksel.

struct DepthTilesPush
{
    uint2 screenSize;   // rozmiar obrazu głębokości w pikselach
    uint tilesX;        // kafli w wierszu
    uint pad;
};
[[vk::push_constant]] ConstantBuffer<DepthTilesPush> push;

[[vk::binding(0, 0)]] Texture2D<float> sceneDepth;
// Na kafel dwie liczby: [0] najdalsza głębokość, [1] najbliższa. CPU czyta ten bufor bezpośrednio.
[[vk::binding(1, 0)]] RWStructuredBuffer<float> tileDepth;

// Głębokości są dodatnie, więc ich bity porównane jako liczby całkowite dają ten sam porządek -
// dzięki temu wystarczą atomowe InterlockedMax/Min na uint.
groupshared uint gFarthest;
groupshared uint gNearest;

[numthreads(16, 16, 1)]
// Kafel głębokości: grupa wątków (piksele kafla) wylicza wspólnie najbliższą i najdalszą głębokość przez operacje
// atomowe na pamięci współdzielonej grupy (InterlockedMin/Max na bitach float - dla liczb >= 0 porządek ten sam).
// CPU sprawdza potem obiekty z tymi kaflami (test zasłonięcia).
void main(uint3 groupId : SV_GroupID, uint3 pixel : SV_DispatchThreadID, uint index : SV_GroupIndex)
{
    if (index == 0)
    {
        gFarthest = 0;
        gNearest = asuint(1.0f);
    }
    GroupMemoryBarrierWithGroupSync();

    // Piksele poza ekranem (ostatni rząd/kolumna kafli) nie wpływają na wynik.
    if (all(pixel.xy < push.screenSize))
    {
        const float d = saturate(sceneDepth.Load(int3(pixel.xy, 0)));
        InterlockedMax(gFarthest, asuint(d));
        InterlockedMin(gNearest, asuint(d));
    }
    GroupMemoryBarrierWithGroupSync();

    if (index == 0)
    {
        const uint tile = groupId.y * push.tilesX + groupId.x;
        tileDepth[tile * 2 + 0] = asfloat(gFarthest);
        tileDepth[tile * 2 + 1] = asfloat(gNearest);
    }
}
