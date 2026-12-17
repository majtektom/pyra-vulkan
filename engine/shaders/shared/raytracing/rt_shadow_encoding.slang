// =====================================================================================
// Format wyników cieni RT - jedno miejsce dla tego, kto pisze (rt/rt_shadows.slang, rt_shadow_window.slang,
// rt_shadow_blur.slang) i kto czyta (deferred przez shared/raytracing/rt_lighting.slang).
//
// Maska świateł piksela (obraz RGBA32F, liczby całkowite do 2^24 są w float dokładne): x - bity 0..23,
// y - 24..47, z - 48..71, w - numer klastra świateł (12 bitów, klastrów jest 3456) + bity 72..83 razy 4096.
// Bit k = 1: k-te światło listy klastra (kierunkowe pierwsze) widzi piksel.
//
// Kanał półcienia (obrazy półcienia, 4 kanały = do 4 świateł): część całkowita = numer światła listy + 1,
// ułamek = widoczność 0..1 ściśnięta do 0,999 (żeby nie przeskoczyć do następnej liczby całkowitej); 0 - pusty kanał.
// Bez zasobów - same funkcje, więc moduł może importować każdy shader.
// =====================================================================================

// Najwięcej świateł z cieniem RT na piksel (bity maski): 63 lokalne z klastra + kierunkowe. Dalsze pozycje listy
// (tylko bez klastrów, ENGINE_LIGHT_CLUSTERS=0) świecą bez cienia.
static const uint kRtMaxShadowLights = 84u;

// Pakuje 84 bity maski (bits: bity 0..31, 32..63, 64..95) i numer klastra do czterech liczb po 24 bity - każda
// mieści się w mantysie float, więc zapis w RGBA32F jest dokładny.
float4 rtPackShadowMask(uint3 bits, uint cluster)
{
    const uint w0 = bits.x & 0xFFFFFFu;
    const uint w1 = (bits.x >> 24u) | ((bits.y & 0xFFFFu) << 8u);
    const uint w2 = (bits.y >> 16u) | ((bits.z & 0xFFu) << 16u);
    const uint w3 = (bits.z >> 8u) & 0xFFFu;
    return float4(float(w0), float(w1), float(w2), float(cluster | (w3 << 12u)));
}

// Odwrotność rtPackShadowMask: maska 84 bity (x - 0..31, y - 32..63, z - 64..83) i numer klastra przez cluster.
uint3 rtUnpackShadowMask(float4 m, out uint cluster)
{
    const uint w0 = uint(m.x);
    const uint w1 = uint(m.y);
    const uint w2 = uint(m.z);
    const uint w3 = uint(m.w);
    cluster = w3 & 0xFFFu;
    return uint3(w0 | (w1 << 24u), (w1 >> 8u) | (w2 << 16u), (w2 >> 16u) | ((w3 >> 12u) << 8u));
}

// Bit k maski 84-bitowej (słowo wybrane przez if - bez indeksowania wektora zmienną).
uint rtMaskBit(uint3 mask, uint k)
{
    uint word = mask.x;
    if (k >= 64u) word = mask.z;
    else if (k >= 32u) word = mask.y;
    return (word >> (k & 31u)) & 1u;
}

// Kanał półcienia dla światła k o widoczności visibility (0..1).
float rtEncodeSoft(uint k, float visibility) { return float(k + 1u) + saturate(visibility) * 0.999; }
// Numer światła listy zapisany w niepustym kanale półcienia.
uint rtSoftLight(float c) { return uint(c) - 1u; }
// Czy niepusty kanał półcienia dotyczy światła k (porównanie bez odejmowania - k + 1 liczy się raz poza pętlą).
bool rtSoftIs(float c, uint k) { return uint(c) == k + 1u; }
// Widoczność 0..1 zapisana w niepustym kanale półcienia.
float rtSoftVisibility(float c) { return saturate(frac(c) / 0.999); }
