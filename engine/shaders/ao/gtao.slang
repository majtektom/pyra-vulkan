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

[[vk::binding(0, 0)]] Texture2D<float4> inputA;      // mainAo: głębokość w układzie kamery (G-Buffer, .x), mainBlur: surowe AO
[[vk::binding(1, 0)]] Texture2D<float4> inputB;      // mainAo: normalna (G-Buffer, [0,1])
[[vk::binding(2, 0)]] RWTexture2D<float2> aoRaw;     // mainAo: (zasłonięcie, odległość od kamery)
[[vk::binding(3, 0)]] RWTexture2D<float> aoOut;      // mainBlur: wynik dla deferred

static const float kPi = 3.14159265;
static const float kHalfPi = 1.57079633;
static const uint kSlices = 2;
static const uint kSteps = 6;

// Pozycja w układzie kamery piksela G-Buffera z jego głębokości (packGBuffer); w = 0 - tło (niebo), brak geometrii.
// Promień przez środek piksela z ogniskowych rzutu (projY = |[1][1]|; NDC Vulkana ma Y w dół, kamera Y w górę).
float4 viewPosAt(int2 pixel)
{
    const float depth = inputA.Load(int3(pixel, 0)).x;
    if (depth <= 0.0) return float4(0, 0, 0, 0);
    const float2 ndc = (float2(pixel) + 0.5) / float2(push.fullW, push.fullH) * 2.0 - 1.0;
    return float4(ndc.x / push.projX * depth, -ndc.y / push.projY * depth, -depth, 1.0);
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
    const float2 scale = float2(push.fullW, push.fullH) / float2(push.aoW, push.aoH);
    const int2 center = int2((float2(id.xy) + 0.5) * scale);
    const float4 P4 = viewPosAt(center);
    if (P4.w == 0.0)
    {
        aoRaw[id.xy] = float2(1.0, 1e9);   // niebo - bez zasłonięcia, "nieskończenie daleko"
        return;
    }
    const float3 P = P4.xyz;
    const float distance = -P.z;
    const float3 Nw = normalize(inputB.Load(int3(center, 0)).xyz * 2.0 - 1.0);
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
            const float2 offset = dir * max(s * radiusPixels, float(step) + 1.0) * scale;
            const int2 q0 = int2(float2(center) + offset);
            const int2 q1 = int2(float2(center) - offset);
            if (all(q0 >= 0) && all(q0 < int2(push.fullW, push.fullH)))
            {
                const float4 S = viewPosAt(q0);
                if (S.w > 0.0)
                {
                    const float3 d = S.xyz - P;
                    const float len = length(d);
                    const float weight = saturate(len * falloffMul + falloffAdd);
                    const float c = lerp(lowCos0, dot(d / max(len, 1e-4), V), weight);
                    horizonCos0 = max(horizonCos0, c);
                }
            }
            if (all(q1 >= 0) && all(q1 < int2(push.fullW, push.fullH)))
            {
                const float4 S = viewPosAt(q1);
                if (S.w > 0.0)
                {
                    const float3 d = S.xyz - P;
                    const float len = length(d);
                    const float weight = saturate(len * falloffMul + falloffAdd);
                    const float c = lerp(lowCos1, dot(d / max(len, 1e-4), V), weight);
                    horizonCos1 = max(horizonCos1, c);
                }
            }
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
    float sum = 0.0;
    float weightSum = 0.0;
    [unroll]
    for (int y = -2; y <= 1; ++y)
    {
        [unroll]
        for (int x = -2; x <= 1; ++x)
        {
            const int2 q = clamp(int2(id.xy) + int2(x, y), int2(0, 0), int2(push.aoW - 1, push.aoH - 1));
            const float2 s = inputA.Load(int3(q, 0)).xy;
            const float w = saturate(1.0 - abs(s.y - c.y) / (0.05 * c.y + 0.1));
            sum += s.x * w;
            weightSum += w;
        }
    }
    aoOut[id.xy] = weightSum > 0.0 ? sum / weightSum : c.x;
}
