// =====================================================================================
// Tablica wszystkich tekstur (bindless, set 0 binding 1) i jej wspólny sampler. Indeksy tekstur przychodzą
// w rekordzie materiału (shared/material/material_data.slang), w push constants albo w UBO klatki (pola *TextureIndex
// w shared/frame/globals.slang). Limit tablicy: kBindlessTextureCount w engine/render/descriptor_layouts.h.
// globalSampler to sampler elementu 0 (domyślna tekstura, createDefaultTextures) - samplery pozostałych elementów nie są używane.
// Sampler powtarza teksturę (REPEAT) - odczyt poza 0..1 trafia w drugą kopię (patrz fogOfWarVisibility).
// =====================================================================================

[[vk::binding(1, 0)]] SamplerState globalSampler;
[[vk::binding(1, 0)]] Texture2D textures[];

// Tekstury zastępcze 1x1 (createDefaultTextures) mają stałe numery: 0 - biała, 1 - płaska normalna, 2 - ORM z samych
// jedynek, 3 - czarna. Materiał bez własnej mapy dostaje jedną z nich.
static const uint kSolidTextureCount = 4u;
static const uint kSolidFlatNormal = 1u;
static const uint kSolidBlack = 3u;

// Odczyt tekstury, która może być zastępcza: jej barwę znamy z góry, więc nie zajmujemy układu teksturującego. Zwykły
// materiał ma 1-2 własne mapy z pięciu - na słabej karcie reszta odczytów to spora część G-Buffera. Numer jest
// jeden dla całego rysowania, więc cała czwórka pikseli idzie tą samą gałęzią (Sample liczy poprawną mipmapę).
float4 sampleOrSolid(uint index, float2 uv)
{
    if (index >= kSolidTextureCount)
        return textures[index].Sample(globalSampler, uv);
    if (index == kSolidFlatNormal)
        return float4(0.5, 0.5, 1.0, 1.0);
    return index == kSolidBlack ? float4(0.0, 0.0, 0.0, 0.0) : float4(1.0, 1.0, 1.0, 1.0);
}
