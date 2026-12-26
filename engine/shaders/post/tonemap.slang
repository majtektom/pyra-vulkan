// Przebieg końcowy: scena HDR + warstwa GUI -> obraz ekranu (swapchain).
//
// Scena jest liczona w HDR (R16G16B16A16_SFLOAT - jasność może przekraczać 1: słońce w wodzie, ogień, niebo).
// Jednostka: 1,0 = "biel papieru", czyli biel zwykłego obrazu SDR. Ten przebieg (trójkąt na cały ekran):
//  1. mapuje jasność sceny na zakres ekranu (tonemapowanie),
//  2. nakłada warstwę GUI (osobny obraz z kolorem przemnożonym przez alfę - GUI nie przechodzi przez krzywą),
//  3. koduje wynik dla rodzaju ekranu:
//     SDR   - kolor liniowy 0..1, kodowanie sRGB robi sprzęt (swapchain *_SRGB),
//     scRGB - liniowy FP16, 1,0 = 80 nitów: mnożymy przez (biel papieru w nitach / 80). Sterownik NVIDII opisuje
//             go kompozytorowi jako biel = 203 nity (set_luminances(0, 80, 203) w protokole Wayland), więc biel
//             papieru 203 daje dokładnie biel pulpitu, a KWin przelicza ją na swoją "jasność SDR",
//     HDR10 - barwy BT.2020 i krzywa PQ (jasność bezwzględna, 1,0 = 10 000 nitów).
//
// Tonemapowanie na ekranie SDR (Renderer::setToneMapping, ENGINE_TONEMAP=none|aces|agx):
//  0 None - samo obcięcie do 0..1 (wygląd jak przed HDR),
//  1 ACES - przybliżenie filmowej krzywej ACES (Narkowicz 2015),
//  2 AgX  - krzywa z Blendera 4: jasne kolory blakną w stronę bieli.
// Na ekranie HDR nie ściskamy wszystkiego do bieli papieru: to, co <= 1, zostaje bez zmian (obraz jak w SDR),
// a jaśniejsze miejsca łagodnie dochodzą do jasności szczytowej ekranu (hdrShoulder).
// Wygładzanie krawędzi FXAA (antialiasing != 0, shared/post/fxaa.slang) też jest tutaj: przed nałożeniem GUI (napisy się
// nie rozmywają) i bez osobnego przebiegu - piksel na krawędzi miesza się z sąsiadem już po krzywej.

import shared.post.fxaa;
import shared.frame.shader_variant;

[[vk::binding(0, 0)]] Texture2D<float4> hdrColor;
[[vk::binding(0, 0)]] SamplerState hdrSampler;
[[vk::binding(1, 0)]] Texture2D<float4> uiColor;      // warstwa GUI: kolor liniowy przemnożony przez alfę
[[vk::binding(1, 0)]] SamplerState uiSampler;
[[vk::binding(2, 0)]] Texture2D<float4> bloomColor;   // poświata jasnych miejsc (połowa rozdzielczości, post/bloom.slang)
[[vk::binding(2, 0)]] SamplerState bloomSampler;
[[vk::binding(3, 0)]] Texture2DArray<float> shadowMaps;   // mapy cieni (kaskady słońca + atlas świateł) - podgląd F6
[[vk::binding(3, 0)]] SamplerState shadowPreviewSampler;

struct TonemapPush
{
    float exposure;         // mnożnik jasności sceny przed krzywą
    uint mode;              // krzywa SDR: 0 None, 1 ACES, 2 AgX
    uint outputMode;        // 0 SDR, 1 scRGB, 2 HDR10 (OutputColorSpace)
    uint uiPresent;         // 0 - w tej klatce nie było nakładek (warstwa GUI nieczyszczona - nie czytać)
    float paperWhiteNits;   // jasność bieli papieru (1,0 sceny) w nitach - ekran HDR
    float peakNits;         // jasność szczytowa ekranu HDR w nitach
    uint debugView;         // 1 - mapa jasności zamiast obrazu (ile pikseli jest jaśniejszych od bieli), 2 - mapy cieni
    float bloomIntensity;   // ile poświaty dodać przed krzywą (0 = bloom wyłączony)
    uint antialiasing;      // 1 - FXAA (Renderer::setAntialiasing, ENGINE_FXAA)
    uint shadowCascades;    // ile kaskad słońca jest w użyciu (podgląd map cieni)
    uint shadowLocalLayer;  // warstwa atlasu cieni świateł lokalnych (kLocalShadowLayer)
    uint upscale;           // 1 - scena mniejsza od ekranu (skala rozdzielczości, graphics_quality.h)
};
[[vk::push_constant]] ConstantBuffer<TonemapPush> push;

struct VertexOutput
{
    float4 position : SV_Position;
};

// Trójkąt zakrywający cały ekran z samego numeru wierzchołka (jak w deferred.slang) - bez bufora wierzchołków.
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

// Ekran HDR: jasność do `knee` bez zmian, powyżej - łagodne dojście (wykładnicze) do maxValue = szczyt ekranu
// w jednostkach bieli papieru. Osobno dla każdego kanału, jak w SDR (tam obcięcie do 1): bardzo jasne barwy
// blakną w stronę bieli - słońce o zachodzie (np. 7 : 2,5 : 0,4) jest żółtobiałe i oślepia, a nie pomarańczowe.
// Wersja zachowująca barwę (skalowanie wszystkich kanałów przez najjaśniejszy) dawała ciemniejszą, nasyconą
// tarczę - na ekranie HDR wyglądała słabiej niż obcięta do bieli w SDR.
float3 hdrShoulder(float3 c, float maxValue)
{
    if (maxValue <= 1.001)
        return saturate(c);   // ekran bez zapasu jasności (SDR) - dokładnie jak obcięcie w SDR
    const float knee = 1.0;   // do bieli bez zmian - zwykła scena wygląda jak w SDR
    const float range = maxValue - knee;
    const float3 over = max(c - knee, 0.0);
    return min(c, knee) + range * (1.0 - exp(-over / range));
}

// Krzywa PQ (SMPTE ST 2084) - kodowanie jasności HDR10: y = jasność / 10 000 nitów (0..1), wynik 0..1.
// Oko widzi różnice jasności względnie, więc PQ daje dużo kodów ciemnym tonom i mało jasnym.
float3 encodePq(float3 y)
{
    const float m1 = 0.1593017578125;
    const float m2 = 78.84375;
    const float c1 = 0.8359375;
    const float c2 = 18.8515625;
    const float c3 = 18.6875;
    const float3 p = pow(saturate(y), m1);
    return pow((c1 + c2 * p) / (1.0 + c3 * p), m2);
}

// Kolor po ekspozycji i poświacie -> "do pokazania" na ekranie danego rodzaju (krzywa albo podgląd jasności, bez GUI).
float3 displayColor(float3 hdr)
{
    if (kFinalRareModes && push.debugView == 1u) {
        // Mapa jasności: do bieli papieru szarości (przyciemnione), powyżej - kolory wg krotności bieli:
        // zielony 1-2x, żółty 2-4x, pomarańczowy 4-8x, czerwony > 8x. Tylko kolorowe miejsca zyskują na ekranie HDR.
        const float m = max(hdr.r, max(hdr.g, hdr.b));
        if (m <= 1.0)
            return (0.3 * dot(hdr, float3(0.2126, 0.7152, 0.0722))).xxx;
        if (m <= 2.0)
            return float3(0.0, 0.8, 0.0);
        if (m <= 4.0)
            return float3(0.9, 0.9, 0.0);
        if (m <= 8.0)
            return float3(1.0, 0.4, 0.0);
        return float3(1.0, 0.0, 0.0);
    }
    if (!kFinalRareModes || push.outputMode == 0u) {
        if (push.mode == 1u)
            return tonemapAces(hdr);
        if (push.mode == 2u)
            return tonemapAgx(hdr);
        return saturate(hdr);
    }
    return hdrShoulder(hdr, push.peakNits / push.paperWhiteNits);
}

// Kolor sceny dokładnie jednego piksela (scena w rozdzielczości ekranu).
float3 sceneDisplayColor(int2 p)
{
    const int3 pixel = int3(p, 0);   // Load - dokładnie ten piksel, bez filtrowania
    float3 hdr = max(hdrColor.Load(pixel).rgb * push.exposure, 0.0);
    // Poświata (bloom) liczona z jasnych pikseli sceny - dodawana przed krzywą, więc na ekranie HDR może
    // przekroczyć biel papieru. Obraz bloom jest w połowie rozdzielczości (stąd >> 1).
    if (push.bloomIntensity > 0.0)
        hdr += bloomColor.Load(int3(pixel.x >> 1, pixel.y >> 1, 0)).rgb * push.bloomIntensity;
    return displayColor(hdr);
}

// Jak mocno wyostrzać powiększoną scenę (0 - wcale). Więcej daje jasne obwódki przy krawędziach.
static const float kUpscaleSharpness = 0.5;

// Scena mniejsza od ekranu: piksel ekranu leży między pikselami sceny. Filtr liniowy uśrednia cztery najbliższe
// (rozmywa), więc oddajemy część kontrastu: kolor odsuwamy od średniej czterech sąsiadów, ale nigdy poza ich zakres -
// bez obwódek. Wygładzanie krawędzi (FXAA) przesuwa punkt odczytu w stronę sąsiada, zamiast mieszać dwa kolory.
float3 upscaledDisplayColor(float2 position)
{
    uint w, h, screenW, screenH;
    hdrColor.GetDimensions(w, h);
    uiColor.GetDimensions(screenW, screenH);   // warstwa GUI ma rozmiar ekranu
    const float2 texel = 1.0 / float2(w, h);
    float2 uv = position / float2(screenW, screenH);
    if (push.antialiasing != 0u && push.debugView == 0u)
    {
        const int2 nearest = clamp(int2(uv * float2(w, h)), int2(0, 0), int2(w, h) - 1);
        const FxaaResult aa = fxaaEdge(hdrColor, hdrSampler, nearest, push.exposure);
        uv += float2(aa.neighborOffset) * aa.blend * texel;
    }
    const float3 c = hdrColor.SampleLevel(hdrSampler, uv, 0).rgb;
    const float3 l = hdrColor.SampleLevel(hdrSampler, uv - float2(texel.x, 0.0), 0).rgb;
    const float3 r = hdrColor.SampleLevel(hdrSampler, uv + float2(texel.x, 0.0), 0).rgb;
    const float3 u = hdrColor.SampleLevel(hdrSampler, uv - float2(0.0, texel.y), 0).rgb;
    const float3 d = hdrColor.SampleLevel(hdrSampler, uv + float2(0.0, texel.y), 0).rgb;
    const float3 sharp = c + (c - (l + r + u + d) * 0.25) * kUpscaleSharpness;
    float3 hdr = clamp(sharp, min(c, min(min(l, r), min(u, d))), max(c, max(max(l, r), max(u, d))));
    hdr = max(hdr * push.exposure, 0.0);
    if (push.bloomIntensity > 0.0)
        hdr += bloomColor.SampleLevel(bloomSampler, uv, 0).rgb * push.bloomIntensity;
    return displayColor(hdr);
}

// Podgląd map cieni (debugView == 2): ekran podzielony na 3 x 2 pola - kaskady słońca (ramki w barwach podglądu
// "Kaskady cieni": czerwona, zielona, niebieska, żółta) i atlas 2 x 2 świateł lokalnych (biała ramka).
// Jasno - blisko światła, czarno - nic nie rzuca cienia (bufor wyczyszczony do 1).
float3 shadowMapPreview(int2 pixel)
{
    uint w, h;
    uiColor.GetDimensions(w, h);   // rozmiar ekranu (scena bywa mniejsza)
    const float2 cell = float2(w, h) / float2(3.0, 2.0);
    const int2 cellIndex = min(int2(float2(pixel) / cell), int2(2, 1));
    const uint tile = uint(cellIndex.y * 3 + cellIndex.x);
    // Kwadrat na środku pola z marginesem; współrzędne 0..1 wewnątrz kwadratu.
    const float side = min(cell.x, cell.y) * 0.92;
    const float2 origin = (float2(cellIndex) + 0.5) * cell - side * 0.5;
    const float2 uv = (float2(pixel) + 0.5 - origin) / side;
    const float3 background = float3(0.02, 0.02, 0.03);
    if (any(uv < 0.0) || any(uv > 1.0)) return background;

    uint layer;
    float3 frame;
    const float3 cascadeFrames[4] = {float3(1.0, 0.25, 0.25), float3(0.25, 1.0, 0.25), float3(0.3, 0.45, 1.0), float3(1.0, 1.0, 0.25)};
    if (tile < min(push.shadowCascades, 4u)) { layer = tile; frame = cascadeFrames[tile]; }
    else if (tile == 4u) { layer = push.shadowLocalLayer; frame = float3(1.0, 1.0, 1.0); }
    else return background;
    // Ramka 3 px; atlas świateł ma też linie podziału na ćwiartki.
    const float border = 3.0 / side;
    if (any(uv < border) || any(uv > 1.0 - border)) return frame;
    if (tile == 4u && any(abs(uv - 0.5) < border * 0.5)) return frame * 0.5;
    // Automatyczny kontrast: scena zajmuje zwykle wąski pasek głębokości mapy (kaskada sięga daleko za nią,
    // atlas ma perspektywę - prawie wszystko blisko 1). Najbliższa i najdalsza głębokość z siatki 6 x 6 próbek pola
    // (w atlasie - z ćwiartki), bez pustych tekseli (1 = nic nie rzuca cienia) - jasno najbliżej światła.
    const float depth = shadowMaps.SampleLevel(shadowPreviewSampler, float3(uv, layer), 0.0);
    if (depth >= 1.0) return float3(0.0, 0.0, 0.0);
    const float2 area = tile == 4u ? float2(0.5, 0.5) : float2(1.0, 1.0);
    const float2 areaStart = tile == 4u ? floor(uv * 2.0) * 0.5 : float2(0.0, 0.0);
    float nearest = 1.0;
    float farthest = 0.0;
    for (int y = 0; y < 6; ++y)
    {
        for (int x = 0; x < 6; ++x)
        {
            const float2 p = areaStart + (float2(x, y) + 0.5) / 6.0 * area;
            const float d = shadowMaps.SampleLevel(shadowPreviewSampler, float3(p, layer), 0.0);
            if (d < 1.0) { nearest = min(nearest, d); farthest = max(farthest, d); }
        }
    }
    nearest = min(nearest, depth);
    farthest = max(farthest, depth);
    return (0.15 + 0.85 * (1.0 - saturate((depth - nearest) / max(farthest - nearest, 1e-5)))).xxx;
}

// Piksel ekranu: scena (ekspozycja, krzywa, FXAA), nałożenie GUI, kodowanie dla ekranu (outputMode).
float4 fragmentMain(VertexOutput input) : SV_Target0
{
    const int3 pixel = int3(int2(input.position.xy), 0);
    // Potok bez rzadkich trybów wie o powiększaniu ze stałej - kompilator wyrzuca drugą drogę.
    const bool upscale = kFinalRareModes ? push.upscale != 0u : kFinalUpscale;
    float3 color;
    if (kFinalRareModes && push.debugView == 2u)   // if, nie ?: - w HLSL ?: liczyłby obie gałęzie
        color = shadowMapPreview(pixel.xy);
    else if (upscale)
        color = upscaledDisplayColor(input.position.xy);
    else
        color = sceneDisplayColor(pixel.xy);
    // FXAA: piksel na krawędzi mieszamy z sąsiadem po drugiej stronie krawędzi (po krzywej - jasne miejsca nie
    // dominują średniej). Większość pikseli kończy na pierwszym teście (brak krawędzi).
    if (push.antialiasing != 0u && push.debugView == 0u && !upscale) {
        const FxaaResult aa = fxaaEdge(hdrColor, hdrSampler, pixel.xy, push.exposure);
        if (aa.blend > 0.0) {
            uint w, h;
            hdrColor.GetDimensions(w, h);
            const int2 neighbor = clamp(pixel.xy + aa.neighborOffset, int2(0, 0), int2(w, h) - 1);
            color = lerp(color, sceneDisplayColor(neighbor), aa.blend);
        }
    }

    // GUI "nad" sceną: kolor przemnożony przez alfę + scena * (1 - alfa). W HDR GUI ma jasność bieli papieru.
    if (push.uiPresent != 0u) {
        const float4 ui = uiColor.Load(pixel);
        color = color * (1.0 - ui.a) + ui.rgb;
    }

    if (kFinalRareModes && push.outputMode == 1u)
        return float4(color * (push.paperWhiteNits / 80.0), 1.0);   // scRGB: 1,0 = 80 nitów
    if (kFinalRareModes && push.outputMode == 2u) {
        // sRGB/BT.709 -> BT.2020 (szersze barwy podstawowe HDR10), potem jasność w nitach i krzywa PQ.
        const float3x3 bt709To2020 = float3x3(0.6274, 0.3293, 0.0433,
                                              0.0691, 0.9195, 0.0114,
                                              0.0164, 0.0880, 0.8956);
        const float3 nits = mul(bt709To2020, color) * push.paperWhiteNits;
        return float4(encodePq(nits / 10000.0), 1.0);
    }
    return float4(color, 1.0);
}
