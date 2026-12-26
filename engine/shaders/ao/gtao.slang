// gtao.slang - zasłonięcie światła otoczenia z ekranu (GTAO, "Ground Truth Ambient Occlusion", Jimenez 2016).
//
// Po co: światło otoczenia (niebo, odbite od ziemi) dociera słabiej do zakamarków - pod koronę drzewa, w kąt
// między ścianą a ziemią, między kamienie. Bez tego obiekty "wiszą" nad terenem. GTAO liczy dla każdego piksela,
// jaka część półkuli nad powierzchnią jest zasłonięta przez sąsiednie piksele (z pozycji w G-Bufferze).
//
// Jak: przez piksel prowadzimy kilka płaszczyzn (plasterków) prostopadłych do ekranu. W każdej idziemy po ekranie
// w obie strony i szukamy najwyższego "horyzontu" - kąta, pod którym widać najwyższą przeszkodę. Wzór całkuje
// widoczne niebo między dwoma horyzontami z wagą cosinusa (tak jak światło pada na powierzchnię) - stąd
// "ground truth": wynik zgadza się z prawdziwym zasłonięciem dla geometrii widocznej na ekranie.
// Liczymy w połowie rozdzielczości, z szumem kąta w kwadracie 4 x 4 pikseli, a drugi przebieg (mainBlur) uśrednia
// ten kwadrat z poszanowaniem krawędzi (różnica głębokości) - szum znika, krawędzie zostają.

struct AoPush
{
    column_major float4x4 view;   // świat -> kamera (x w prawo, y w górę, kamera patrzy w -Z)
    float projX;                  // macierz rzutu [0][0] - ogniskowa w jednostkach NDC (poziomo)
    float projY;                  // |[1][1]| - pionowo
    float radius;                 // promień szukania przeszkód w jednostkach świata
    float falloff;                // część promienia, na której wpływ przeszkody wygasa (0..1)
    float strength;               // wykładnik wyniku (1 = fizycznie, więcej = mocniej)
    float maxPixels;              // największy promień na ekranie (piksele AO) - blisko kamery
    uint fullW;                   // rozmiar G-Buffera
    uint fullH;
    uint aoW;                     // rozmiar obrazu AO (połowa)
    uint aoH;
    uint pad0;
    uint pad1;
};
[[vk::push_constant]] ConstantBuffer<AoPush> push;

[[vk::binding(0, 0)]] Texture2D<float4> inputA;      // mainHalfDepth: głębokość kamery z G-Buffera (.x), mainAo: mała głębokość, mainBlur: surowe AO
[[vk::binding(0, 0)]] SamplerState inputSampler;     // bez filtrowania, zatrzymuje się na brzegu obrazu
[[vk::binding(1, 0)]] Texture2D<float4> inputB;      // mainAo: normalna (G-Buffer, [0,1])
[[vk::binding(2, 0)]] RWTexture2D<float2> aoRaw;     // mainAo: (zasłonięcie, odległość od kamery)
[[vk::binding(3, 0)]] RWTexture2D<float> aoOut;      // mainHalfDepth: mała głębokość, mainBlur: wynik dla deferred

static const float kPi = 3.14159265;
static const float kHalfPi = 1.57079633;
static const uint kSlices = 2;
static const uint kSteps = 6;

// Piksel G-Buffera, z którego piksel obrazu AO bierze głębokość i normalną.
int2 fullPixel(int2 aoPixel)
{
    return int2((float2(aoPixel) + 0.5) * float2(push.fullW, push.fullH) / float2(push.aoW, push.aoH));
}

// Krok 1: głębokość w rozmiarze obrazu AO. Krok 2 czyta 25 głębokości rozrzuconych po ekranie - z G-Buffera (64 bity na piksel,
// pełna rozdzielczość) prawie każdy odczyt szedł do pamięci. W małym jednokanałowym obrazie sąsiednie próbki leżą w tym
// samym kawałku pamięci podręcznej karty.
[numthreads(8, 8, 1)]
void mainHalfDepth(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= push.aoW || id.y >= push.aoH) return;
    aoOut[id.xy] = inputA.Load(int3(fullPixel(int2(id.xy)), 0)).x;
}

// Promień przez środek piksela w układzie kamery, na głębokość 1 (ogniskowe z rzutu: projY = |[1][1]|; NDC Vulkana ma Y w dół,
// kamera Y w górę): xy = piksel * scale + bias, z = -1. Stałe dla klatki - liczone raz na wątek, nie przy każdej próbce.
struct ViewRays
{
    float2 scale, bias;
};

// Współczynniki promieni dla kamery tej klatki.
ViewRays viewRays()
{
    const float2 toView = float2(1.0 / push.projX, -1.0 / push.projY);
    const float2 invSize = 1.0 / float2(push.fullW, push.fullH);
    ViewRays rays;
    rays.scale = 2.0 * invSize * toView;
    rays.bias = (invSize - 1.0) * toView;
    return rays;
}

// Pozycja w układzie kamery piksela obrazu AO z jego głębokości (packGBuffer); głębokość 0 to tło (niebo), brak geometrii.
float3 viewPosition(ViewRays rays, int2 pixel, float depth)
{
    return float3((float2(fullPixel(pixel)) * rays.scale + rays.bias) * depth, -depth);
}

// Cosinus kąta, pod którym z P widać próbkę w pikselu, po wygaszeniu z odległością. Poza ekranem i na niebie (nic nie
// zasłania) - lowCos, czyli horyzont bez zmian.
float sampleHorizon(ViewRays rays, int2 pixel, float3 P, float3 V, float lowCos, float falloffMul, float falloffAdd)
{
    if (any(uint2(pixel) >= uint2(push.aoW, push.aoH))) return lowCos;   // ujemne współrzędne jako uint są ogromne
    const float depth = inputA.Load(int3(pixel, 0)).x;
    const float3 d = viewPosition(rays, pixel, depth) - P;
    const float lengthSq = max(dot(d, d), 1e-8);
    const float invLength = rsqrt(lengthSq);
    const float weight = saturate(lengthSq * invLength * falloffMul + falloffAdd);
    return depth > 0.0 ? lerp(lowCos, dot(d, V) * invLength, weight) : lowCos;
}

// Szum 4 x 4 (macierz Bayera) - kolejne wartości możliwie daleko od siebie; rozmycie 4 x 4 go uśrednia.
float bayer4(uint2 p)
{
    static const float m[16] = {0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5};
    return (m[(p.y & 3) * 4 + (p.x & 3)] + 0.5) / 16.0;
}

[numthreads(8, 8, 1)]
// GTAO dla jednego piksela (połowa rozdzielczości): w kilku kierunkach na ekranie szukamy "horyzontu" - najwyższego
// kąta, pod którym widać geometrię w promieniu aoRadius. Im wyżej horyzont po obu stronach, tym mniej nieba widzi
// punkt i tym ciemniej (całka z cosinusem po łuku między horyzontami). Wynik: widoczność 0..1 i głębokość do rozmycia.
void mainAo(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= push.aoW || id.y >= push.aoH) return;
    const int2 center = int2(id.xy);
    const float centerDepth = inputA.Load(int3(center, 0)).x;
    if (centerDepth <= 0.0)
    {
        aoRaw[id.xy] = float2(1.0, 1e9);   // niebo - bez zasłonięcia, "nieskończenie daleko"
        return;
    }
    const ViewRays rays = viewRays();
    const float3 P = viewPosition(rays, center, centerDepth);
    const float distance = -P.z;
    const float3 Nw = normalize(inputB.Load(int3(fullPixel(center), 0)).xyz * 2.0 - 1.0);
    const float3 N = normalize(mul((float3x3)push.view, Nw));
    const float3 V = normalize(-P);

    // Promień w pikselach obrazu AO: rzut promienia w świecie z tej odległości.
    float radiusPixels = push.radius * push.projY * 0.5 * float(push.aoH) / max(distance, 1e-3);
    if (radiusPixels < 1.0)
    {
        aoRaw[id.xy] = float2(1.0, distance);   // obiekt tak daleko, że promień to mniej niż piksel
        return;
    }
    radiusPixels = min(radiusPixels, push.maxPixels);

    // Wygaszanie wpływu przeszkody między (1 - falloff) * radius a radius od punktu.
    const float falloffRange = max(push.falloff * push.radius, 1e-3);
    const float falloffMul = -1.0 / falloffRange;
    const float falloffAdd = (push.radius - falloffRange) / falloffRange + 1.0;

    const float noiseAngle = bayer4(id.xy);
    const float noiseStep = frac(noiseAngle * 7.0 + 0.37);
    float visibility = 0.0;
    [unroll]
    for (uint slice = 0; slice < kSlices; ++slice)
    {
        const float phi = (float(slice) + noiseAngle) * kPi / float(kSlices);
        const float2 dir = float2(cos(phi), sin(phi));               // kierunek na ekranie (y w dół)
        const float3 dirView = float3(dir.x, -dir.y, 0.0);           // ten sam kierunek w układzie kamery (y w górę)
        const float3 orthoDir = dirView - dot(dirView, V) * V;
        const float3 axis = normalize(cross(orthoDir, V));
        const float3 projN = N - axis * dot(N, axis);                // normalna rzucona na płaszczyznę plasterka
        const float projNLength = length(projN);
        const float signN = sign(dot(orthoDir, projN));
        const float cosN = saturate(dot(projN, V) / max(projNLength, 1e-4));
        const float n = signN * acos(cosN);                          // kąt normalnej od kierunku do kamery

        // Najniższe możliwe horyzonty: brzeg półkuli nad powierzchnią po obu stronach.
        const float lowCos0 = cos(n + kHalfPi);
        const float lowCos1 = cos(n - kHalfPi);
        float horizonCos0 = lowCos0;   // strona +dir
        float horizonCos1 = lowCos1;   // strona -dir
        [unroll]
        for (uint step = 0; step < kSteps; ++step)
        {
            // Próbki gęściej blisko punktu (kwadrat), z przesunięciem z szumu.
            float s = (float(step) + noiseStep) / float(kSteps);
            s = s * s;
            const float2 offset = dir * max(s * radiusPixels, float(step) + 1.0);
            const int2 q0 = int2(floor(float2(center) + 0.5 + offset));
            const int2 q1 = int2(floor(float2(center) + 0.5 - offset));
            horizonCos0 = max(horizonCos0, sampleHorizon(rays, q0, P, V, lowCos0, falloffMul, falloffAdd));
            horizonCos1 = max(horizonCos1, sampleHorizon(rays, q1, P, V, lowCos1, falloffMul, falloffAdd));
        }
        // Całka widocznego nieba z wagą cosinusa między horyzontami h0 (strona -dir) i h1 (strona +dir).
        float h0 = -acos(clamp(horizonCos1, -1.0, 1.0));
        float h1 = acos(clamp(horizonCos0, -1.0, 1.0));
        h0 = n + clamp(h0 - n, -kHalfPi, kHalfPi);
        h1 = n + clamp(h1 - n, -kHalfPi, kHalfPi);
        const float sinN = sin(n);
        const float arc0 = (cosN + 2.0 * h0 * sinN - cos(2.0 * h0 - n)) * 0.25;
        const float arc1 = (cosN + 2.0 * h1 * sinN - cos(2.0 * h1 - n)) * 0.25;
        visibility += projNLength * (arc0 + arc1);
    }
    visibility = saturate(visibility / float(kSlices));
    aoRaw[id.xy] = float2(pow(visibility, push.strength), distance);
}

// Uśrednienie kwadratu 4 x 4 (okres szumu) z wagą podobieństwa odległości - nie miesza obiektu z tłem.
[numthreads(8, 8, 1)]
// Rozmycie 4x4 z wagą głębokości: sąsiad o bardzo innej odległości (inny obiekt) prawie się nie liczy - szum AO
// znika, a krawędzie obiektów zostają ostre.
void mainBlur(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= push.aoW || id.y >= push.aoH) return;
    const float2 c = inputA.Load(int3(id.xy, 0)).xy;
    // Kwadrat 4 x 4 (piksele -2..1) to cztery odczyty Gather po 2 x 2 piksele - osobno zasłonięcie (R) i odległość (G).
    const float2 texel = 1.0 / float2(push.aoW, push.aoH);
    const float invRange = 1.0 / (0.05 * c.y + 0.1);
    float sum = 0.0;
    float weightSum = 0.0;
    [unroll]
    for (int i = 0; i < 4; ++i)
    {
        const float2 uv = (float2(id.xy) + float2((i & 1) * 2 - 1, (i >> 1) * 2 - 1)) * texel;
        const float4 ao = inputA.GatherRed(inputSampler, uv);
        const float4 w = saturate(1.0 - abs(inputA.GatherGreen(inputSampler, uv) - c.y) * invRange);
        sum += dot(ao, w);
        weightSum += dot(w, float4(1.0, 1.0, 1.0, 1.0));
    }
    aoOut[id.xy] = weightSum > 0.0 ? sum / weightSum : c.x;
}
