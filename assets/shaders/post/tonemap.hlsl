// Tonemapowanie: scena jest liczona w HDR (R16G16B16A16_SFLOAT - jasność może przekraczać 1, np. słońce
// w wodzie, ogień, niebo), a monitor pokazuje tylko 0..1. Ten przebieg (trójkąt na cały ekran) zamienia jasność
// HDR na kolor ekranu. Swapchain jest sRGB - zwracamy kolor LINIOWY, kodowanie sRGB robi sprzęt przy zapisie.
//
// Tryby (Renderer::setToneMapping, ENGINE_TONEMAP=none|aces|agx):
//  0 None - samo obcięcie do 0..1 (wygląd jak dawniej, gdy scena szła prosto do swapchaina),
//  1 ACES - przybliżenie filmowej krzywej ACES (Narkowicz 2015): miękkie przejście jasnych miejsc w biel,
//           więcej kontrastu, lekkie przesycenie barw,
//  2 AgX  - krzywa z Blendera 4: jasne kolory blakną w stronę bieli (słońce nie robi się "jaskrawopomarańczowe"),
//           bardziej neutralna niż ACES.
// exposure - mnożnik jasności przed krzywą (1 = bez zmiany).

[[vk::binding(0, 0)]] Texture2D<float4> hdrColor;
[[vk::binding(0, 0)]] SamplerState hdrSampler;

[[vk::push_constant]] cbuffer TonemapPush
{
    float exposure;
    uint mode;
    float2 pad;
};

struct VertexOutput
{
    float4 position : SV_Position;
};

// Trójkąt zakrywający cały ekran z samego numeru wierzchołka (jak w deferred.hlsl) - bez bufora wierzchołków.
VertexOutput vertexMain(uint vid : SV_VertexID)
{
    VertexOutput o;
    const float2 uv = float2((vid << 1) & 2, vid & 2);
    o.position = float4(uv * 2.0 - 1.0, 0.0, 1.0);
    return o;
}

// ACES (dopasowanie Narkowicza): wymierna funkcja przybliżająca krzywą filmową; wynik już w 0..1.
float3 tonemapAces(float3 x)
{
    return saturate((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14));
}

// Krzywa kontrastu AgX: wielomian 6. stopnia dopasowany do krzywej sigmoidalnej ("S") na wejściu 0..1
// (logarytm jasności po przeskalowaniu) - ciemne i jasne końce łagodnie spłaszczone.
float3 agxContrast(float3 x)
{
    const float3 x2 = x * x;
    const float3 x4 = x2 * x2;
    return 15.5 * x4 * x2 - 40.14 * x4 * x + 31.96 * x4 - 6.868 * x2 * x + 0.4298 * x2 + 0.1191 * x - 0.00232;
}

// AgX: przejście do przestrzeni "wejściowej" AgX (macierz lekko mieszająca kanały - jasne barwy blakną
// równomiernie), logarytm jasności w zakresie [-12,47; 4,03] stopni ekspozycji, krzywa kontrastu
// i powrót do liniowego sRGB. Macierze jak w źródle (GLSL, kolumnami) - w HLSL mnożymy mul(v, M),
// co daje ten sam wynik.
float3 tonemapAgx(float3 color)
{
    const float3x3 agxIn = float3x3(0.842479062253094, 0.0423282422610123, 0.0423756549057051,
                                    0.0784335999999992, 0.878468636469772, 0.0784336,
                                    0.0792237451477643, 0.0791661274605434, 0.879142973793104);
    const float3x3 agxOut = float3x3(1.19687900512017, -0.0528968517574562, -0.0529716355144438,
                                     -0.0980208811401368, 1.15190312990417, -0.0980434501171241,
                                     -0.0990297440797205, -0.0989611768448433, 1.15107367264116);
    const float minEv = -12.47393;
    const float maxEv = 4.026069;
    float3 v = mul(max(color, 1e-10), agxIn);
    v = clamp(log2(v), minEv, maxEv);
    v = (v - minEv) / (maxEv - minEv);
    v = agxContrast(v);
    v = mul(v, agxOut);
    // Krzywa AgX daje wartości "do pokazania" (z gammą 2,2) - potęga 2,2 wraca do liniowych dla swapchaina sRGB.
    return pow(saturate(v), 2.2);
}

// Piksel ekranu: jasność HDR z obrazu sceny razy ekspozycja, potem wybrana krzywa (mode z push constants).
float4 fragmentMain(VertexOutput input) : SV_Target0
{
    // Load - dokładnie ten piksel (obraz HDR ma rozmiar ekranu), bez filtrowania.
    const float3 hdr = hdrColor.Load(int3(input.position.xy, 0)).rgb * exposure;
    float3 ldr;
    if (mode == 1u)
        ldr = tonemapAces(hdr);
    else if (mode == 2u)
        ldr = tonemapAgx(hdr);
    else
        ldr = saturate(hdr);
    return float4(ldr, 1.0);
}
