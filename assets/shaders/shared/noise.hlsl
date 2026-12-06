#ifndef SHARED_NOISE_HLSL
#define SHARED_NOISE_HLSL
// =====================================================================================
// Szumy dla shaderów (chmury, gwiazdy, droga mleczna) - odpowiednik engine/core/noise.h po stronie GPU.
//
//   hash21(p), hash13(p)    - pseudolosowa liczba 0..1 dla punktu 2D / 3D (ta sama wejściowa = ten sam wynik)
//   valueNoise2(p)          - szum wartości 2D 0..1: wartości losowe w węzłach siatki, gładko interpolowane
//   valueNoise3(p)          - to samo w 3D (na kierunkach patrzenia nie ma szwów)
//   fbm2(p, oktawy)         - suma oktaw szumu 2D, każda obrócona (osie oktaw się nie pokrywają) - chmury
//   fbm3(p, oktawy)         - suma oktaw szumu 3D - mgławice, droga mleczna
//   worley2(p)              - szum komórkowy: odległość do najbliższego losowego punktu
//   smoothWorley2(p, k)     - to samo z miękkim minimum: bez ostrych krawędzi między komórkami (kłęby chmur)
// =====================================================================================

// Mieszanie liczb całkowitych (PCG): dobre "losowe" bity także dla dużych współrzędnych. Wersja na floatach
// (frac(p * 443.9)) traciła przy nich dokładność - sąsiednie komórki szumu dostawały powiązane wartości i w chmurach
// pojawiały się proste krawędzie.
uint pcgHash(uint v)
{
    uint state = v * 747796405u + 2891336453u;
    uint word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
    return (word >> 22u) ^ word;
}

// Liczba 0..1 dla komórki siatki 2D (część ułamkowa p jest pomijana - podajemy węzeł siatki).
float hash21(float2 p)
{
    int2 i = int2(floor(p));
    return float(pcgHash(uint(i.x) + pcgHash(uint(i.y)))) * (1.0 / 4294967295.0);
}

// Pseudolosowa liczba 0..1 z punktu 3D (szybki hash bez sinusa - stabilny na każdej karcie).
float hash13(float3 p)
{
    p = frac(p * 0.1031);
    p += dot(p, p.zyx + 31.32);
    return frac((p.x + p.y) * p.z);
}

// Szum wartości 2D: losowe wartości w węzłach siatki, płynnie interpolowane wewnątrz komórki.
float valueNoise2(float2 p)
{
    float2 i = floor(p);           // węzeł siatki
    float2 f = frac(p);            // położenie w komórce
    f = f * f * (3.0 - 2.0 * f);   // gładka interpolacja (smoothstep)
    float a = hash21(i);
    float b = hash21(i + float2(1.0, 0.0));
    float c = hash21(i + float2(0.0, 1.0));
    float d = hash21(i + float2(1.0, 1.0));
    return lerp(lerp(a, b, f.x), lerp(c, d, f.x), f.y);
}

// Szum wartości 3D: interpolacja 8 narożników komórki (trzy razy lerp - po x, y i z).
float valueNoise3(float3 p)
{
    float3 i = floor(p), f = frac(p);
    f = f * f * (3.0 - 2.0 * f);
    float n00 = lerp(hash13(i), hash13(i + float3(1, 0, 0)), f.x);
    float n10 = lerp(hash13(i + float3(0, 1, 0)), hash13(i + float3(1, 1, 0)), f.x);
    float n01 = lerp(hash13(i + float3(0, 0, 1)), hash13(i + float3(1, 0, 1)), f.x);
    float n11 = lerp(hash13(i + float3(0, 1, 1)), hash13(i + float3(1, 1, 1)), f.x);
    return lerp(lerp(n00, n10, f.y), lerp(n01, n11, f.y), f.z);
}

// Fractal Brownian motion 2D: każda oktawa 2,3x drobniejsza i 2x słabsza, obrócona względem poprzedniej.
float fbm2(float2 p, int octaves)
{
    float2x2 rot = float2x2(0.8, 0.6, -0.6, 0.8);
    float val = 0.0, amp = 0.5, freq = 1.0;
    for (int i = 0; i < octaves; i++)
    {
        val += amp * valueNoise2(p * freq);
        freq *= 2.3;
        amp *= 0.5;
        p = mul(p, rot) * 1.3;
    }
    return val;
}

// Fractal Brownian motion 3D (wynik mniej więcej 0..1).
float fbm3(float3 p, int octaves)
{
    float s = 0.0, a = 0.5;
    for (int i = 0; i < octaves; ++i) { s += valueNoise3(p) * a; p = p * 2.03 + 7.1; a *= 0.5; }
    return s;
}

// Szum komórkowy (Worley) 2D, 0..~1: w każdej komórce siatki losowy punkt, wynik - odległość do najbliższego.
// Odpowiednik noise::worley3 z core/noise.h.
float worley2(float2 p)
{
    float2 i = floor(p), f = frac(p);
    float best = 1.0;
    for (int y = -1; y <= 1; ++y)
    {
        for (int x = -1; x <= 1; ++x)
        {
            float2 o = float2(x, y);
            float2 r = float2(hash21(i + o), hash21(i + o + 17.31));
            best = min(best, length(o + r - f));
        }
    }
    return best;
}

// Gładki szum komórkowy: zamiast min(odległości) "miękkie minimum" -log(suma exp(-k*d))/k. Zwykły Worley ma między
// komórkami ostre, proste grzbiety (wyglądają jak kryształ); tu przechodzą łagodnie. Większe k - bliżej zwykłego.
float smoothWorley2(float2 p, float k)
{
    float2 i = floor(p), f = frac(p);
    float sum = 0.0;
    for (int y = -1; y <= 1; ++y)
    {
        for (int x = -1; x <= 1; ++x)
        {
            float2 o = float2(x, y);
            float2 r = float2(hash21(i + o), hash21(i + o + 17.31));
            sum += exp(-k * length(o + r - f));
        }
    }
    return -log(max(sum, 1e-6)) / k;
}

#endif
