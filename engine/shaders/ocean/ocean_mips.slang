// =====================================================================================
// Mipmapy map fal oceanu (OceanWaves, object/ocean_waves.cpp) liczone compute.
//
// Grupa 16 x 16 wątków czyta kafel 16 x 16 tekseli poziomu sourceLevel i w pamięci współdzielonej uśrednia go
// czterokrotnie: zapisuje od razu 4 kolejne poziomy (8 x 8, 4 x 4, 2 x 2, 1 x 1 na kafel). Dwa przebiegi:
// poziom 0 (256) -> 1..4 i poziom 4 (16) -> 5..8. Zwykły vkCmdBlitImage wymaga bariery po każdym poziomie -
// przy 6 małych obrazach kosztuje to więcej niż sama FFT.
// =====================================================================================

struct OceanMipsPush
{
    uint sourceLevel;   // poziom wejściowy (0 albo 4); wyniki - 4 kolejne poziomy
    uint pad0;
    uint pad1;
    uint pad2;
};
[[vk::push_constant]] ConstantBuffer<OceanMipsPush> push;

// Wszystkie poziomy jednego obrazu (widok każdego poziomu osobno - obraz do zapisu ma jeden poziom w widoku).
[[vk::binding(0, 0)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> level0;
[[vk::binding(1, 0)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> level1;
[[vk::binding(2, 0)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> level2;
[[vk::binding(3, 0)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> level3;
[[vk::binding(4, 0)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> level4;
[[vk::binding(5, 0)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> level5;
[[vk::binding(6, 0)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> level6;
[[vk::binding(7, 0)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> level7;
[[vk::binding(8, 0)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> level8;

// Odczyt poziomu wejściowego (0 albo 4).
float4 loadSource(uint level, uint2 texel)
{
    if (level == 0u) return level0[texel];
    return level4[texel];
}

// Zapis tekselu poziomu level (1..8) - obrazów do zapisu nie da się indeksować zmienną, stąd łańcuch warunków.
void storeLevel(uint level, uint2 texel, float4 value)
{
    if (level == 1u) level1[texel] = value;
    else if (level == 2u) level2[texel] = value;
    else if (level == 3u) level3[texel] = value;
    else if (level == 4u) level4[texel] = value;
    else if (level == 5u) level5[texel] = value;
    else if (level == 6u) level6[texel] = value;
    else if (level == 7u) level7[texel] = value;
    else level8[texel] = value;
}

groupshared float4 gTile[16][16];

// Kafel 16 x 16 -> 4 kolejne poziomy. Każdy krok: wątki z lewego górnego rogu (coraz mniej) uśredniają po 4 teksele
// z poprzedniego kroku. Bariery poza warunkami - przez nie muszą przejść wszystkie wątki grupy.
[numthreads(16, 16, 1)]
void mainDownsample(uint3 groupId : SV_GroupID, uint3 local : SV_GroupThreadID, uint3 id : SV_DispatchThreadID)
{
    gTile[local.y][local.x] = loadSource(push.sourceLevel, id.xy);
    GroupMemoryBarrierWithGroupSync();

    [unroll] for (uint step = 1u; step <= 4u; ++step)
    {
        const uint size = 16u >> step;   // tekseli kafla na nowym poziomie
        const bool active = local.x < size && local.y < size;
        float4 average = float4(0.0, 0.0, 0.0, 0.0);
        if (active)
        {
            const uint2 p = local.xy * 2u;
            average = 0.25 * (gTile[p.y][p.x] + gTile[p.y][p.x + 1u] + gTile[p.y + 1u][p.x] + gTile[p.y + 1u][p.x + 1u]);
            storeLevel(push.sourceLevel + step, groupId.xy * size + local.xy, average);
        }
        GroupMemoryBarrierWithGroupSync();   // wszyscy przeczytali stary kafel
        if (active) gTile[local.y][local.x] = average;
        GroupMemoryBarrierWithGroupSync();   // nowy kafel gotowy do następnego kroku
    }
}
