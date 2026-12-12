#ifndef SHARED_FXAA_HLSL
#define SHARED_FXAA_HLSL

// FXAA (Fast Approximate Anti-Aliasing, T. Lottes, wersja 3.11 "quality") - wygładzanie krawędzi na gotowym obrazie.
//
// Deferred nie może tanio użyć MSAA (cały G-Buffer x4), więc szukamy krawędzi w obrazie: piksel, którego jasność
// mocno różni się od sąsiadów, leży na krawędzi. Sprawdzamy, czy krawędź jest pozioma czy pionowa, idziemy wzdłuż
// niej w obie strony aż do jej końców i z odległości do bliższego końca wiemy, jak bardzo piksel jest "przykryty"
// przez sąsiada po drugiej stronie krawędzi (schodek ząbka). Wynik: sąsiad, z którym zmieszać piksel, i waga.
//
// Wersja dla obrazu HDR: jasność do wykrywania krawędzi ściskamy (l / (1 + l), potem pierwiastek - jak gamma), bo
// FXAA zakłada jasności 0..1 rozłożone mniej więcej tak, jak widzi je oko. Samo mieszanie robi wywołujący na
// kolorach PO krzywej tonemapowania (fxaaBlend), a nie na HDR - inaczej bardzo jasny piksel (słońce w wodzie)
// zdominowałby średnią i ząbek zostałby widoczny.

// Progi: krawędź = różnica jasności sąsiedztwa większa niż 1/8 najjaśniejszego (ale co najmniej 1/32 - ciemne
// miejsca bez szumu). Subpiksel: jak mocno wygładzać pojedyncze piksele (0 - wcale, 1 - mocno rozmywa).
static const float kFxaaEdgeThreshold = 0.125;
static const float kFxaaEdgeThresholdMin = 0.0312;
static const float kFxaaSubpixelQuality = 0.75;
// Kroki szukania końca krawędzi (w pikselach) - najpierw dokładnie, dalej coraz większymi skokami.
static const uint kFxaaSearchSteps = 10;
static const float kFxaaStepSize[kFxaaSearchSteps] = {1.0, 1.0, 1.0, 1.0, 1.5, 2.0, 2.0, 2.0, 4.0, 8.0};

// Wynik: z którym sąsiadem (przesunięcie o 1 piksel) zmieszać piksel i z jaką wagą (0 - nie mieszać).
struct FxaaResult
{
    int2 neighborOffset;
    float blend;
};

// Jasność do wykrywania krawędzi z koloru HDR (po ekspozycji): ściśnięta do 0..1 i "gamma" pierwiastkiem.
float fxaaLuma(float3 hdr)
{
    const float l = max(dot(hdr, float3(0.2126, 0.7152, 0.0722)), 0.0);
    return sqrt(l / (1.0 + l));
}

// Jasność piksela (Load - bez filtrowania; poza obrazem - piksel brzegowy).
float fxaaLumaAt(Texture2D<float4> tex, int2 p, int2 size, float exposure)
{
    return fxaaLuma(tex.Load(int3(clamp(p, int2(0, 0), size - 1), 0)).rgb * exposure);
}

// Jasność w dowolnym punkcie uv (filtr liniowy - średnia dwóch rzędów pikseli wzdłuż krawędzi).
float fxaaLumaUv(Texture2D<float4> tex, SamplerState s, float2 uv, float exposure)
{
    return fxaaLuma(tex.SampleLevel(s, uv, 0).rgb * exposure);
}

// Główna funkcja FXAA dla piksela `pixel` obrazu HDR `tex` (sampler musi filtrować liniowo i obcinać do brzegu).
FxaaResult fxaaEdge(Texture2D<float4> tex, SamplerState s, int2 pixel, float exposure)
{
    FxaaResult result;
    result.neighborOffset = int2(0, 0);
    result.blend = 0.0;

    uint w, h;
    tex.GetDimensions(w, h);
    const int2 size = int2(w, h);
    const float2 texel = 1.0 / float2(size);
    const float2 uv = (float2(pixel) + 0.5) * texel;

    // 1. Jasność piksela i czterech sąsiadów - bez wyraźnej różnicy nie ma krawędzi (większość obrazu kończy tutaj).
    const float lumaC = fxaaLumaAt(tex, pixel, size, exposure);
    const float lumaD = fxaaLumaAt(tex, pixel + int2(0, 1), size, exposure);
    const float lumaU = fxaaLumaAt(tex, pixel + int2(0, -1), size, exposure);
    const float lumaL = fxaaLumaAt(tex, pixel + int2(-1, 0), size, exposure);
    const float lumaR = fxaaLumaAt(tex, pixel + int2(1, 0), size, exposure);
    const float lumaMin = min(lumaC, min(min(lumaD, lumaU), min(lumaL, lumaR)));
    const float lumaMax = max(lumaC, max(max(lumaD, lumaU), max(lumaL, lumaR)));
    const float range = lumaMax - lumaMin;
    if (range < max(kFxaaEdgeThresholdMin, lumaMax * kFxaaEdgeThreshold))
        return result;

    // 2. Narożniki i kierunek krawędzi: porównujemy zmiany jasności w pionie i w poziomie (druga pochodna).
    const float lumaDL = fxaaLumaAt(tex, pixel + int2(-1, 1), size, exposure);
    const float lumaUR = fxaaLumaAt(tex, pixel + int2(1, -1), size, exposure);
    const float lumaUL = fxaaLumaAt(tex, pixel + int2(-1, -1), size, exposure);
    const float lumaDR = fxaaLumaAt(tex, pixel + int2(1, 1), size, exposure);
    const float lumaDownUp = lumaD + lumaU;
    const float lumaLeftRight = lumaL + lumaR;
    const float lumaLeftCorners = lumaDL + lumaUL;
    const float lumaDownCorners = lumaDL + lumaDR;
    const float lumaRightCorners = lumaDR + lumaUR;
    const float lumaUpCorners = lumaUR + lumaUL;
    const float edgeHorizontal = abs(-2.0 * lumaL + lumaLeftCorners) + abs(-2.0 * lumaC + lumaDownUp) * 2.0 +
                                 abs(-2.0 * lumaR + lumaRightCorners);
    const float edgeVertical = abs(-2.0 * lumaU + lumaUpCorners) + abs(-2.0 * lumaC + lumaLeftRight) * 2.0 +
                               abs(-2.0 * lumaD + lumaDownCorners);
    const bool horizontal = edgeHorizontal >= edgeVertical;

    // 3. Po której stronie piksela leży krawędź: tam, gdzie zmiana jasności jest większa.
    const float luma1 = horizontal ? lumaU : lumaL;   // strona "ujemna" (w górę / w lewo)
    const float luma2 = horizontal ? lumaD : lumaR;   // strona "dodatnia" (w dół / w prawo)
    const float gradient1 = luma1 - lumaC;
    const float gradient2 = luma2 - lumaC;
    const bool negativeSide = abs(gradient1) >= abs(gradient2);
    const float gradientScaled = 0.25 * max(abs(gradient1), abs(gradient2));
    const float side = negativeSide ? -1.0 : 1.0;
    const float lumaLocalAverage = 0.5 * ((negativeSide ? luma1 : luma2) + lumaC);

    // 4. Szukanie końców krawędzi: idziemy po linii między pikselem a sąsiadem (pół piksela w bok), aż jasność
    // odbiegnie od średniej obu stron - tam kończy się ząbek.
    const float stepAcross = horizontal ? texel.y : texel.x;
    float2 edgeUv = uv;
    if (horizontal) edgeUv.y += side * stepAcross * 0.5;
    else edgeUv.x += side * stepAcross * 0.5;
    const float2 along = horizontal ? float2(texel.x, 0.0) : float2(0.0, texel.y);

    float2 uv1 = edgeUv - along;
    float2 uv2 = edgeUv + along;
    float lumaEnd1 = fxaaLumaUv(tex, s, uv1, exposure) - lumaLocalAverage;
    float lumaEnd2 = fxaaLumaUv(tex, s, uv2, exposure) - lumaLocalAverage;
    bool reached1 = abs(lumaEnd1) >= gradientScaled;
    bool reached2 = abs(lumaEnd2) >= gradientScaled;
    if (!reached1) uv1 -= along;
    if (!reached2) uv2 += along;
    for (uint i = 2; i < kFxaaSearchSteps && !(reached1 && reached2); ++i) {
        if (!reached1) lumaEnd1 = fxaaLumaUv(tex, s, uv1, exposure) - lumaLocalAverage;
        if (!reached2) lumaEnd2 = fxaaLumaUv(tex, s, uv2, exposure) - lumaLocalAverage;
        reached1 = abs(lumaEnd1) >= gradientScaled;
        reached2 = abs(lumaEnd2) >= gradientScaled;
        if (!reached1) uv1 -= along * kFxaaStepSize[i];
        if (!reached2) uv2 += along * kFxaaStepSize[i];
    }

    // 5. Waga z odległości do bliższego końca: piksel na środku długiego schodka - prawie bez zmian, przy końcu
    // schodka - pół na pół z sąsiadem. Tylko gdy koniec "zmienia się" w stronę przeciwną niż piksel.
    const float distance1 = horizontal ? (uv.x - uv1.x) : (uv.y - uv1.y);
    const float distance2 = horizontal ? (uv2.x - uv.x) : (uv2.y - uv.y);
    const bool closerTo1 = distance1 < distance2;
    const float distanceFinal = min(distance1, distance2);
    const float edgeLength = distance1 + distance2;
    const float pixelOffset = 0.5 - distanceFinal / edgeLength;
    const bool centerSmaller = lumaC < lumaLocalAverage;
    const bool correctVariation = ((closerTo1 ? lumaEnd1 : lumaEnd2) < 0.0) != centerSmaller;
    float blend = correctVariation ? pixelOffset : 0.0;

    // 6. Wygładzanie subpikselowe: pojedynczy jasny/ciemny piksel (np. cienka gałąź) mieszamy wg różnicy od średniej
    // sąsiedztwa 3 x 3 - krawędź za krótka na szukanie końców i tak migotałaby przy ruchu kamery.
    const float lumaAverage = (2.0 * (lumaDownUp + lumaLeftRight) + lumaLeftCorners + lumaRightCorners) / 12.0;
    const float subpixel1 = saturate(abs(lumaAverage - lumaC) / range);
    const float subpixel2 = (-2.0 * subpixel1 + 3.0) * subpixel1 * subpixel1;
    blend = max(blend, subpixel2 * subpixel2 * kFxaaSubpixelQuality);

    result.neighborOffset = horizontal ? int2(0, int(side)) : int2(int(side), 0);
    result.blend = blend;
    return result;
}

#endif
