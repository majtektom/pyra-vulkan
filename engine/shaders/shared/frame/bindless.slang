// =====================================================================================
// Tablica wszystkich tekstur (bindless, set 0 binding 1) i jej wspólny sampler. Indeksy tekstur przychodzą
// w rekordzie materiału (shared/material/material_data.slang), w push constants albo w UBO klatki (pola *TextureIndex
// w shared/frame/globals.slang). Limit tablicy: kBindlessTextureCount w engine/render/descriptor_layouts.h.
// globalSampler to sampler elementu 0 (domyślna tekstura, createDefaultTextures) - samplery pozostałych elementów nie są używane.
// Sampler powtarza teksturę (REPEAT) - odczyt poza 0..1 trafia w drugą kopię (patrz fogOfWarVisibility).
// =====================================================================================

[[vk::binding(1, 0)]] SamplerState globalSampler;
[[vk::binding(1, 0)]] Texture2D textures[];
