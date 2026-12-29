// =====================================================================================
// Ocean: tafla wody z falami FFT, załamaniem, odbiciem i pianą (OceanRenderer, object/ocean_renderer.cpp).
//
// Jak to działa:
// - Fale liczy wcześniej w klatce compute (ocean_fft.slang, metoda Tessendorfa): 3 kaskady - łaty L x L metrów
//   z długimi, średnimi i krótkimi falami, każda jako obraz przesunięcia (x, wysokość, z, piana) i nachylenia.
// - Siatka leży wokół kamery (gęsta pod kamerą, rzadka w oddali - komórki rosną wykładniczo, ich rozmiar rośnie
//   liniowo z odległością). Shader wierzchołków przesuwa wierzchołek falami z mipmapy dobranej do rozmiaru komórki
//   (krótszej fali siatka nie odda - zamiast niej byłyby kanciaste "diamenty").
// - Shader pikseli bierze normalną z nachyleń wszystkich kaskad (mipmapy same uśredniają fale mniejsze od piksela).
// - Grubość wody bierze z głębokości sceny pod taflą: płycizna przy brzegu jest prawie przezroczysta (widać piasek),
//   głębia ma kolor wody. Kolor wody oświetla prawdziwe słońce (sceneLights[0]) i światło otoczenia.
// - Odbicie: promień po obrazie sceny (SSR) liczy osobny przebieg w połowie rozdzielczości (reflectionMain, przed
//   rysowaniem tafli); gdzie promień nic nie trafił - niebo z mapy otoczenia (IBL). Przy odbiciach RT brakujące miejsca
//   (to, czego nie ma na ekranie) uzupełnia promień w BVH sceny (reflectionRtMain).
// =====================================================================================

import shared.lighting.light_types;
import shared.lighting.light_clusters;         // lightsAt: światła lokalne sięgające piksela
import shared.lighting.light_eval;             // unpackLocalLight: zasięg i stożek lampy
import shared.lighting.surface_lighting;       // applyAtmosphere: mgła odległości i mgła wojny
import shared.lighting.environment_lighting;   // ambientLight: światło nieba dla koloru głębiny

import shared.frame.globals;   // UBO klatki
import shared.frame.bindless;  // tablica tekstur bindless i jej sampler
import shared.frame.environment_map;
import shared.frame.scene_lights;
import shared.frame.shadow_map;
import shared.shadows.sun_shadow;
import shared.shadows.shadow_pcf;
import shared.math.noise;   // szum piany
import ocean.ocean_common;   // obrót łat fal
import rt.rt_common;            // scena w BVH (set 1) - tylko reflectionRtMain
import rt.rt_radiance_common;   // traceRadiance - co widzi promień odbicia

// Parametry oceanu przesyłane co klatkę (układ = OceanRenderer::PushConstants w ocean_renderer.cpp, 128 B).
struct OceanPushConstants
{
    float4 cameraPosition;      // xyz = kamera, w = komórka siatki pod kamerą [m]
    float gridReach;            // odległość od środka do brzegu pierwszego poziomu siatki [m]
    float gridMorphEnd;         // część tej odległości, od której węzły poziomu są w pełni zsunięte
    float cameraSurface;        // wysokość tafli (Y, z falami) nad kamerą - do światła pod wodą
    float clarity;              // przejrzystość wody: 1 - typowa, 2 - widać dwa razy dalej
    float4 cascadeLength;       // xyz = bok łaty kaskady fal [m], w = odchylenie wysokości tafli [m]
    uint4 displacementIndex;    // xyz = mapy przesunięcia kaskad (bindless), w = odbicia SSR (0xFFFFFFFF - brak)
    uint4 slopeIndex;           // xyz = mapy nachylenia kaskad (bindless), w = kopia koloru sceny (w przebiegu odbić
                                // 0xFFFFFFFF - bez promienia po obrazie)
    float time;                 // czas fal [s] (pasek piany przy brzegu)
    float waterLevel;           // poziom spokojnej wody (wysokość Y)
    float slopeDeviation;       // typowe nachylenie fal (RMS) - szerokość odblasku słońca
    float foamStart;            // ściśnięcie tafli, od którego jest piana grzbietów (z wiatru i ustawień gry)
    uint sceneDepthIndex;       // indeks bindless głębokości sceny (grubość wody, SSR)
    float foamWidth;            // o tyle większe ściśnięcie = pełna piana
    float2 foamDrift;           // przesunięcie wzoru piany z wiatrem (x, z)
    float2 windDirection;       // dokąd wieje (x, z), jednostkowy
    float foamStreaks;          // siła smug piany (silny wiatr) 0..1
    float mirror;               // 1 - gładka tafla (ostre odbicie nieba), 0 - zwykłe fale
};
[[vk::push_constant]] ConstantBuffer<OceanPushConstants> push;

static const uint kNoImage = 0xFFFFFFFFu;   // brak obrazu w bindless
// Udział kaskady w normalnej pikseli: najkrótsze fale (kaskada 2) mają tę samą stromość co długie, więc w odbiciu
// nieba dawałyby wyraźne jasne łatki ("małe fale na fali"); przyciszone zostawiają tylko fakturę.
static const float kCascadeNormalWeight[3] = { 1.0, 0.8, 0.4 };
// Udział kaskady w pianie: łamią się długie i średnie grzbiety; najkrótsze fale (zmarszczki) nie robią piany.
static const float kCascadeFoamWeight[3] = { 1.0, 0.8, 0.0 };

// Przesunięcie punktu tafli p (x, wysokość, z) z wszystkich kaskad, uśrednione do rozmiaru komórki siatki: poziom
// mipmapy, na którym teksel ma ok. 2 komórki (fala krótsza niż ok. 4 komórki znika z kształtu siatki - zostaje
// w normalnej pikseli).
float3 waveDisplacement(float2 p, float cell)
{
    float3 offset = float3(0.0, 0.0, 0.0);
    [unroll] for (uint c = 0u; c < kCascadeCount; ++c)
    {
        const float texel = push.cascadeLength[c] / kCascadeResolution;
        const float lod = log2(max(2.0 * cell / texel, 1.0));
        const float3 d = textures[push.displacementIndex[c]].SampleLevel(globalSampler, toPatch(p, c) / push.cascadeLength[c], lod).xyz;
        const float2 horizontal = toWorld(d.xz, c);
        offset += float3(horizontal.x, d.y, horizontal.y);
    }
    return offset;
}

// Nachylenie tafli od jednej kaskady (osie świata) z próbki mapy nachylenia: dY/dX = dY/dx / (1 - ściśnięcie) - tafla
// ściśnięta przy grzbiecie jest bardziej stroma. Ściśnięcie ograniczone, żeby zawinięty grzbiet nie dał
// nieskończonego nachylenia. Liczone osobno w każdej kaskadzie, bo ściśnięcie jest podane wzdłuż osi jej łaty.
float2 cascadeSlope(float4 s, uint c)
{
    return toWorld(s.xy * kCascadeNormalWeight[c] / max(1.0 - s.zw, 0.2), c);
}

// Największa anizotropia odczytu map fal. Patrząc wzdłuż tafli piksel pokrywa pas wody wiele razy dłuższy niż szerszy;
// sampler sceny składa go nawet z 16 próbek, a przy 6 odczytach na piksel była to ponad połowa kosztu całej tafli.
// Nachylenie (kształt odbić i odblasku) dostaje więcej niż gładkie mapy wysokości i piany.
static const float kSlopeAnisotropy = 4.0;
static const float kHeightAnisotropy = 2.0;

// Pas wody pod pikselem: o ile zmienia się punkt tafli na sąsiedni piksel w poziomie (dx) i w pionie (dy).
struct WaveFootprint
{
    float2 dx;
    float2 dy;
};
// Pochodne położenia na tafli z ograniczoną anizotropią: krótsza jest wydłużana do 1/anisotropy dłuższej, więc sampler
// weźmie mniej próbek z bardziej rozmytej mipmapy.
WaveFootprint waveFootprint(float2 p, float anisotropy)
{
    WaveFootprint f;
    f.dx = ddx(p);
    f.dy = ddy(p);
    const float lengthX = max(length(f.dx), 1e-6);
    const float lengthY = max(length(f.dy), 1e-6);
    const float shortest = max(lengthX, lengthY) / anisotropy;
    f.dx *= max(shortest / lengthX, 1.0);
    f.dy *= max(shortest / lengthY, 1.0);
    return f;
}

// Odczyt mapy fal kaskady c w punkcie tafli p (mapa w układzie łaty, pochodne obrócone tak samo jak położenie).
float4 sampleWaveMap(uint textureIndex, float2 p, WaveFootprint f, uint c)
{
    const float scale = 1.0 / push.cascadeLength[c];
    return textures[textureIndex].SampleGrad(globalSampler, toPatch(p, c) * scale, toPatch(f.dx, c) * scale, toPatch(f.dy, c) * scale);
}

// Ile razy zmarszczki odblasku (sparkleSlope) są mniejsze od fal najdrobniejszej kaskady.
static const float kSparkleScale = 4.3;

// Normalna tafli z sumy nachyleń kaskad.
float3 normalFromSlope(float2 slope)
{
    return normalize(float3(-slope.x, 1.0, -slope.y));
}

// Fale w jednym punkcie tafli (wynik sampleWaves).
struct WaveSample
{
    float3 normal;
    float height;   // wysokość nad poziomem spokojnej wody [m]
    float foam;     // ściśnięcie tafli z pamięcią (0..1) - grzbiety, które się łamią
};

// Fale w pikselu: normalna, wysokość i piana. Filtr tekstur (mipmapy + anizotropia) sam wygasza fale
// mniejsze od piksela - daleka woda nie migocze.
WaveSample sampleWaves(float2 p)
{
    float2 slope = float2(0.0, 0.0);
    WaveSample w;
    w.height = 0.0;
    w.foam = 0.0;
    const WaveFootprint slopeFootprint = waveFootprint(p, kSlopeAnisotropy);
    const WaveFootprint heightFootprint = waveFootprint(p, kHeightAnisotropy);
    [unroll] for (uint c = 0u; c < kCascadeCount; ++c)
    {
        const float4 s = sampleWaveMap(push.slopeIndex[c], p, slopeFootprint, c);
        const float4 d = sampleWaveMap(push.displacementIndex[c], p, heightFootprint, c);
        slope += cascadeSlope(s, c);
        w.height += d.y;
        w.foam += d.w * kCascadeFoamWeight[c];   // suma: grzywa tam, gdzie średnia fala łamie się na długiej
    }
    w.normal = normalFromSlope(slope);
    return w;
}

// Sama normalna fal (bez wysokości i piany) - przebieg odbić czyta tylko mapy nachylenia, nie przesunięcia.
float3 sampleWaveNormal(float2 p)
{
    float2 slope = float2(0.0, 0.0);
    const WaveFootprint f = waveFootprint(p, kSlopeAnisotropy);
    [unroll] for (uint c = 0u; c < kCascadeCount; ++c)
    {
        slope += cascadeSlope(sampleWaveMap(push.slopeIndex[c], p, f, c), c);
    }
    return normalFromSlope(slope);
}

// Nachylenie najdrobniejszych zmarszczek, krótszych niż fale z FFT: najmniejsza kaskada czytana w kilkukrotnym
// pomniejszeniu. Używa go tylko odblask świateł (iskry na mokrej tafli) - odbicie nieba i kolor wody ich nie widzą,
// bo tam dawały wrażenie "małych fal na fali". Przy ciszy mapa nachyleń jest zerowa, więc iskry też znikają.
// f - pas wody pod pikselem (waveFootprint) policzony przez wołającego: pochodnych nie wolno liczyć wewnątrz if.
float2 sparkleSlope(float2 p, WaveFootprint f)
{
    const uint c = kCascadeCount - 1u;
    f.dx *= kSparkleScale;
    f.dy *= kSparkleScale;
    return cascadeSlope(sampleWaveMap(push.slopeIndex[c], p * kSparkleScale, f, c), c);
}

// Odczyt głębokości sceny w pikselu uv i odtworzenie punktu świata (valid = false dla nieba).
float3 sceneWorldPosition(float2 uv, uint depthTextureIndex, out bool valid)
{
    float depth = textures[depthTextureIndex].SampleLevel(globalSampler, uv, 0).r;
    valid = depth < 0.99999;
    float2 ndc = uv * 2.0 - 1.0;
    float4 world = mul(invViewProj, float4(ndc, depth, 1.0));
    return world.xyz / max(world.w, 0.00001);
}

// Odległość od kamery wzdłuż osi widoku z wartości bufora głębokości (rzut perspektywiczny) - to samo co viewDepthOf punktu
// sceny, ale bez odtwarzania go dwiema macierzami; w pętli odbić to większość rachunków.
float viewDepthFromBuffer(float depth)
{
    return proj[2][3] / (depth + proj[2][2]);
}

// Odległość punktu od kamery wzdłuż osi widoku (dodatnia przed kamerą).
float viewDepthOf(float3 worldPos)
{
    return -mul(view, float4(worldPos, 1.0)).z;
}

// Najjaśniejsze miejsca odbicia przycięte: tarczę słońca w odbiciu liczy osobno lightSpecular (z cieniem), bez tego każda
// zmarszczka pokazywałaby drugie słońce.
float3 limitedSky(float3 sky)
{
    return sky * min(1.0, 1.5 / max(dot(sky, float3(0.2126, 0.7152, 0.0722)), 0.0001));
}

// Niebo odbite w gładkiej tafli: promień, który nie trafił w teren, kończy się w punkcie nieba widocznym na ekranie -
// chmury są wtedy tak ostre jak nad horyzontem (mapa otoczenia ma na to za mało pikseli). clipRay - kierunek promienia
// w przestrzeni rzutu (punkt w nieskończoności). Na falach nie działa (push.mirror = 0): wystarcza mapa otoczenia.
float3 reflectedScreenSky(float4 clipRay, uint colorIndex, uint depthIndex, out float confidence)
{
    confidence = 0.0;
    if (push.mirror <= 0.0 || clipRay.w <= 0.0) return float3(0.0, 0.0, 0.0);
    const float2 uv = clipRay.xy / clipRay.w * 0.5 + 0.5;
    const float edge = max(abs(uv.x - 0.5), abs(uv.y - 0.5)) * 2.0;
    if (edge >= 0.98) return float3(0.0, 0.0, 0.0);
    if (textures[depthIndex].SampleLevel(globalSampler, uv, 0).r < 0.99999) return float3(0.0, 0.0, 0.0);   // teren, nie niebo
    confidence = push.mirror * (1.0 - smoothstep(0.6, 0.98, edge));
    return limitedSky(textures[colorIndex].SampleLevel(globalSampler, uv, 0).rgb);
}

// Odległość, po której promień opuszcza pudełko obiektów w kadrze (sceneMin/Max w UBO) - dalej nie ma w co trafić.
float sceneExitDistance(float3 origin, float3 ray)
{
    const float3 lo = float3(sceneMinX, sceneMinY, sceneMinZ);
    const float3 hi = float3(sceneMaxX, sceneMaxY, sceneMaxZ);
    const float3 wall = select(ray >= 0.0, hi, lo);
    const float3 slope = max(abs(ray), 1e-5) * select(ray >= 0.0, float3(1.0, 1.0, 1.0), float3(-1.0, -1.0, -1.0));
    const float3 exits = (wall - origin) / slope;
    return min(exits.x, min(exits.y, exits.z));
}

// Kolor sceny odbitej w wodzie: promień idzie po obrazie (głębokość sceny); zwraca pewność trafienia 0..1.
// Punkt promienia w przestrzeni rzutu i jego głębokość w układzie kamery zmieniają się liniowo z odległością, więc
// liczymy je raz (początek + kierunek) - w pętli zostaje tylko odczyt głębokości sceny.
float3 traceScreenReflection(float3 origin, float3 ray, uint colorIndex, uint depthIndex, out float confidence)
{
    confidence = 0.0;
    if (ray.y <= 0.0) return float3(0.0, 0.0, 0.0);
    const float4 clipOrigin = mul(proj, mul(view, float4(origin, 1.0)));
    const float4 clipStep = mul(proj, mul(view, float4(ray, 0.0)));
    const float depthOrigin = viewDepthOf(origin);
    const float depthStep = -mul(view, float4(ray, 0.0)).z;
    const float aboveWater = push.waterLevel + push.cascadeLength.w;   // wyżej niż typowe grzbiety fal

    // Większość promieni leci w niebo: bez tej granicy każdy robił wszystkie 40 kroków. Ostatni krok wypada już za
    // granicą - trafienie między nim a poprzednim dalej się liczy.
    const float sceneExit = sceneExitDistance(origin, ray);
    float previousAlong = 0.0;
    float previousDelta = -1.0;
    [loop] for (int step = 1; step <= 40 && previousAlong <= sceneExit; ++step)
    {
        // Kroki rosną - blisko dokładnie, dalej zgrubnie: połowa kroków na pierwsze 440 m, ostatni sięga ok. 4,6 km
        // (dalekie góry też mają się odbijać).
        const float squared = float(step * step);
        const float along = 1.0 + squared * 0.5 + squared * squared * 0.0015;
        const float4 clip = clipOrigin + clipStep * along;
        if (clip.w <= 0.0) break;
        const float2 uv = clip.xy / clip.w * 0.5 + 0.5;
        if (any(uv <= 0.002) || any(uv >= 0.998)) break;

        const float sceneDepth = textures[depthIndex].SampleLevel(globalSampler, uv, 0).r;
        const bool valid = sceneDepth < 0.99999;   // nie niebo
        const float delta = depthOrigin + depthStep * along - viewDepthFromBuffer(sceneDepth);
        // Punkt świata (jego wysokość) dopiero przy możliwym trafieniu.
        bool hit = valid && delta >= 0.0 && (previousDelta < 0.0 || delta < 2.0 + along * 0.05);
        if (hit)
        {
            const float4 world = mul(invViewProj, float4(uv * 2.0 - 1.0, sceneDepth, 1.0));
            hit = world.y > aboveWater * world.w;
        }
        if (hit)
        {
            // Trafienie między poprzednim a tym krokiem - zawężenie połowieniem odcinka.
            float low = previousAlong;
            float high = along;
            [unroll] for (int r = 0; r < 5; ++r)
            {
                const float middle = (low + high) * 0.5;
                const float4 mClip = clipOrigin + clipStep * middle;
                const float mDepth = textures[depthIndex].SampleLevel(globalSampler, mClip.xy / mClip.w * 0.5 + 0.5, 0).r;
                if (mDepth < 0.99999 && depthOrigin + depthStep * middle >= viewDepthFromBuffer(mDepth)) high = middle;
                else low = middle;
            }
            const float4 hitClip = clipOrigin + clipStep * high;
            const float2 hitUv = hitClip.xy / hitClip.w * 0.5 + 0.5;
            const float edge = max(abs(hitUv.x - 0.5), abs(hitUv.y - 0.5)) * 2.0;
            confidence = 1.0 - smoothstep(0.75, 0.98, edge);   // przy krawędzi ekranu wygasza (brak danych dalej)
            // Jasność przycięta jak dla nieba: odbita żarówka lampy byłaby białą kropką skaczącą po falach (odblask
            // lampy na wodzie liczy localLightsOnWater).
            return limitedSky(textures[colorIndex].SampleLevel(globalSampler, saturate(hitUv), 0).rgb);
        }
        previousDelta = valid ? delta : -1.0;
        previousAlong = along;
    }
    return reflectedScreenSky(clipStep, colorIndex, depthIndex, confidence);
}

// Niebo odbite w kierunku R: mapa otoczenia (IBL), bez niej - barwy otoczenia. Promień nie schodzi pod horyzont
// (mapa ma tam ziemię, a woda leży niżej). lod - rozmycie (dalekie fale rozmywają odbicie).
float3 skyReflection(float3 R, float lod)
{
    const float3 skyRay = normalize(float3(R.x, max(R.y, 0.02), R.z));
    if (iblEnabled != 0u)
    {
        if (push.mirror <= 0.0)
            return limitedSky(environmentMap.SampleLevel(environmentSampler, skyRay, lod).rgb * iblIntensity);
        // Gładka tafla pokazałaby pojedyncze teksele mapy (kwadraty) - średnia z 4 próbek rozsuniętych o ok. 1 teksel
        // (1/64 radiana) wygładza ich krawędzie. Na falach zbędna: kwadraty rozbija sama normalna.
        const float3 side = normalize(cross(skyRay, float3(0.0, 1.0, 0.001))) * (push.mirror / 64.0);
        const float3 up = cross(side, skyRay);
        float3 sky = float3(0.0, 0.0, 0.0);
        // [loop]: rozwinięta trzymałaby w rejestrach cztery odczyty naraz i cały shader wody liczyłby 8 pikseli zamiast 16.
        [loop] for (int i = 0; i < 4; ++i)
        {
            const float3 offset = side * ((i & 1) != 0 ? 1.0 : -1.0) + up * ((i & 2) != 0 ? 1.0 : -1.0);
            sky += limitedSky(environmentMap.SampleLevel(environmentSampler, skyRay + offset, lod + push.mirror).rgb * iblIntensity);
        }
        return sky * 0.25;
    }
    return lerp(ambientGroundColor.rgb, ambientColor.rgb, saturate(skyRay.y * 2.0)) * max(ambientStrength, 0.2) * 1.6;
}

// Odblask światła (słońca, lampy) na falach (GGX): ostry przy spokojnej wodzie blisko, rozmyty na dalekich falach.
float lightSpecular(float3 N, float3 V, float3 L, float roughness)
{
    // Wektor połówkowy tylko w iloczynach i jedno dzielenie na końcu - te same przekształcenia co w pbrDirectLight (pbr.slang).
    const float VdotL = dot(V, L);
    const float invLength = rsqrt(max(2.0 + 2.0 * VdotL, 1e-8));
    const float NdotH = saturate((dot(N, L) + dot(N, V)) * invLength);
    const float NdotL = saturate(dot(N, L));
    const float NdotV = max(dot(N, V), 0.001);
    const float a = roughness * roughness;
    const float d = NdotH * NdotH * (a * a - 1.0) + 1.0;
    const float k = a * 0.5;
    const float x = 1.0 - saturate((1.0 + VdotL) * invLength);
    const float x2 = x * x;
    const float F = 0.02 + 0.98 * (x2 * x2 * x);
    const float smith = (NdotL * (1.0 - k) + k) * (NdotV * (1.0 - k) + k);
    return min(a * a * NdotL * F / (4.0 * 3.14159265 * d * d * smith), 3.0);   // górny limit - pojedyncze piksele nie świecą jak lampa
}

// Światła lokalne (pochodnie, reflektory) klastra piksela: zasięg, stożek i cień jak dla reszty sceny. N i roughness - te same co w odblasku
// słońca, więc lampa na wzburzonej wodzie daje długą rozsypaną ścieżkę, a na gładkiej - pojedynczy błysk.
// lampShadows - cienie policzone wcześniej (shadowsForLighting). Dodaje wprost do podanych sum (osobne sumy to 6 liczb więcej w rejestrach):
// illumination - światło wpadające w wodę (koloruje toń i pianę), specular - odblaski lamp na falach.
void addLocalLightsOnWater(float3 worldPos, float3 N, float3 V, float roughness, uint lampShadows, inout float3 illumination,
                           inout float3 specular)
{
    const LightRange range = lightsAt(worldPos);
    for (uint k = directionalLightCount; k < range.total; ++k)
    {
        const uint lightIndex = lightIndexIn(range, k);
        float3 L;
        float3 radiance;
        unpackLocalLight(lightIndex, worldPos, L, radiance);
        if (L.y <= 0.0 || dot(radiance, float3(1.0, 1.0, 1.0)) <= 0.0) continue;   // lampa pod wodą nie świeci na taflę
        radiance *= shadowOfLamp(lampShadows, lightIndex);
        illumination += radiance * (L.y / 3.14159265);
        specular += radiance * lightSpecular(N, V, L, roughness);
    }
}

// Głębokość wody [m], do której sięga piana przyboju.
static const float kShoreFoamDepth = 2.0;

// Smugi piany z wiatrem (pokrycie 0..1): wichura zbiera pianę w długie, wąskie pasy. Szum rozciągnięty wzdłuż wiatru
// (smuga ma kilkadziesiąt metrów długości i ok. 1 m szerokości), lekko falujący i z przerwami; strzępy wycina z niego
// foamLace. Z daleka - średnia, żeby nie migotał.
float windStreaks(float2 p, float footprint)
{
    const float along = dot(p, push.windDirection);
    float across = dot(p, float2(-push.windDirection.y, push.windDirection.x));
    across += (valueNoise2(float2(along * 0.03, across * 0.06)) - 0.5) * 8.0;
    const float lines = valueNoise2(float2(along * 0.03, across * 0.8)) * 0.55 + valueNoise2(float2(along * 0.15, across * 2.6)) * 0.45;
    const float patches = smoothstep(0.25, 0.7, valueNoise2(p * 0.025));
    return lerp(smoothstep(0.45, 0.85, lines) * patches, 0.08, smoothstep(0.5, 2.5, footprint));
}

// Koronka piany: zamienia pokrycie (0..1 - ile piany jest w tym miejscu) na jej wzór. Dwie warstwy szumu komórkowego
// płyną z różną prędkością, więc wzór ciągle się przekształca; szum jest największy na granicach komórek, czyli tworzy
// sieć nitek z dziurami. Położenie wygięte szumem (bez tego widać równy "plaster miodu"), a drobny szum to pęcherzyki
// szarpiące brzeg. Próg spada z pokryciem: rzadka piana to pojedyncze nitki, gęsta - biel z dziurkami.
// Daleko, gdzie oczka są mniejsze od piksela, wynik przechodzi w średnią (bez migotania).
float foamLace(float2 p, float coverage, float footprint)
{
    const float2 bend = (float2(valueNoise2(p * 0.8), valueNoise2(p * 0.8 + 37.0)) - 0.5) * 1.6;
    // Każda warstwa przechodzi w swoją średnią, gdy jej oczka zbliżają się do rozmiaru piksela - inaczej migocze w ruchu.
    const float coarse = worley2(p * 0.75 + bend - push.foamDrift * 0.4);
    const float fine = lerp(worley2(p * 2.6 + bend * 1.7 + push.foamDrift * 0.5), 0.42, smoothstep(0.12, 0.4, footprint));
    const float bubbles = lerp(valueNoise2(p * 11.0 - push.foamDrift), 0.5, smoothstep(0.03, 0.12, footprint));
    const float web = coarse * 0.5 + fine * 0.35 + bubbles * 0.15;
    const float threshold = lerp(0.62, 0.22, coverage);
    const float soft = smoothstep(0.05, 0.4, footprint) * 0.12;   // dalej brzeg nitek miękki - ostry skakałby między pikselami
    const float lace = smoothstep(threshold - 0.04 - soft, threshold + 0.14 + soft, web)
                       * lerp(0.65, 1.0, smoothstep(0.2, 0.7, fine * 0.5 + bubbles * 0.5));   // pęcherzyki także w środku bieli
    // Pod nitkami cienka mleczna warstwa - pęcherzyki wbite pod taflę; też z wzorem, bo gładka wyglądała jak smuga dymu.
    const float veil = coverage * 0.35 * smoothstep(0.25, 0.6, web);
    return lerp(max(lace * lerp(0.6, 0.97, coverage), veil), coverage * 0.6, smoothstep(0.15, 0.7, footprint));
}

struct VertexInput
{
    [[vk::location(0)]] float3 position : POSITION;   // x, z = numer węzła w kratce poziomu, y = numer poziomu
};

struct VertexOutput
{
    float4 position : SV_Position;
    [[vk::location(0)]] float3 worldPos : TEXCOORD0;
    [[vk::location(1)]] float2 gridPos : TEXCOORD1;   // punkt tafli przed przesunięciem falami (współrzędne map fal)
};

struct FragmentInput
{
    [[vk::location(0)]] float3 worldPos : TEXCOORD0;
    [[vk::location(1)]] float2 gridPos : TEXCOORD1;
};

// Od tej części odległości do brzegu poziomu siatki węzły zaczynają się zsuwać do kratki następnego poziomu.
static const float kMorphStart = 0.6;
// Komórek pełnej siatki od środka poziomu do jego brzegu (kLevelHalfCells w ocean_renderer.cpp).
static const float kLevelHalfCells = 64.0;

// Punkt tafli (x, z) dla węzła siatki. Węzły każdego poziomu leżą w stałych miejscach świata (wielokrotności komórki
// poziomu): przy ruchu kamery fale nie są próbkowane co klatkę w innych punktach, więc kształt tafli nie drży.
// Ku brzegowi poziomu nieparzyste węzły zsuwają się do parzystych, aż zostanie z nich kratka dwa razy większych komórek -
// dokładnie ta, od której zaczyna się następny poziom; przejście jest płynne i bez szczelin.
float2 gridPoint(float3 node)
{
    const float levelScale = exp2(node.y);
    const float cell = push.cameraPosition.w * levelScale;
    const float2 index = floor(push.cameraPosition.xz / cell) + node.xz;   // numer węzła liczony od środka świata
    const float2 p = index * cell;
    const float2 fromCamera = abs(p - push.cameraPosition.xz);
    const float part = max(fromCamera.x, fromCamera.y) / (push.gridReach * levelScale);   // 1 - brzeg poziomu
    const float morph = saturate((part - kMorphStart) / (push.gridMorphEnd - kMorphStart));
    const float2 odd = index - 2.0 * floor(index * 0.5);
    return p - odd * cell * morph;
}

// Shader wierzchołków: siatka wokół kamery + przesunięcie falami z map FFT.
VertexOutput vertexMain(VertexInput input)
{
    VertexOutput output;
    const float2 p = gridPoint(input.position);
    // Fale uśredniamy do komórki rosnącej płynnie z odległością od kamery, a nie do komórki poziomu - inaczej na granicy
    // poziomów kształt fal zmieniałby się skokiem, widocznym jako prosta linia na wodzie. Tak samo dla siatki odbić (ma
    // komórki 2 x większe), bo odbicia muszą pasować do tafli.
    const float cell = (push.gridReach + 2.0 * distance(p, push.cameraPosition.xz)) / kLevelHalfCells;
    const float3 displaced = float3(p.x, push.waterLevel, p.y) + waveDisplacement(p, cell);

    output.position = mul(proj, mul(view, float4(displaced, 1.0)));
    output.worldPos = displaced;
    output.gridPos = p;
    return output;
}

// Normalna fal (pełna) i normalna odbić (spłaszczona) w pikselu. Pełna normalna przy wysokich falach rozrzuca
// promienie odbicia na wszystkie strony - połowa pikseli odbija jasne niebo nad horyzontem (białe pasy i iskry),
// a odbicie brzegu rozpada się na szum. Kształt fal dalej widać w załamaniu, pianie i samej geometrii.
void surfaceNormals(float3 N, float3 V, out float3 normal, out float3 reflectionNormal)
{
    // Normalna odwrócona od kamery (tył fali przy patrzeniu wzdłuż tafli) dawałaby czarne piksele.
    normal = N;
    if (dot(normal, V) < 0.02) normal = normalize(normal + V * (0.02 - dot(normal, V)));
    reflectionNormal = normalize(lerp(normal, float3(0.0, 1.0, 0.0), 0.45));
    if (dot(reflectionNormal, V) < 0.02)
        reflectionNormal = normalize(reflectionNormal + V * (0.02 - dot(reflectionNormal, V)));
}

// Pochłanianie wody [1/m] (czerwień ginie najszybciej) i barwa światła rozproszonego w toni.
static const float3 kWaterAbsorption = float3(0.32, 0.09, 0.07);
static const float3 kWaterAlbedo = float3(0.012, 0.075, 0.105);

// Jaka część światła (każdy kanał osobno) zostaje po przejściu drogi `path` metrów w wodzie.
float3 waterTransmittance(float path)
{
    return exp(-kWaterAbsorption * path / push.clarity);
}

// Fresnel wody: ile światła tafla odbija (2% patrząc z góry, do 100% przy samej tafli).
float waterFresnel(float NdotV)
{
    const float x = 1.0 - NdotV;
    const float x2 = x * x;
    return 0.02 + 0.98 * (x2 * x2 * x);
}

// Waga odbicia sceny (SSR): patrząc z góry (kamera RTS) woda odbija tylko 2-3% światła - śledzenie promienia po
// obrazie (najdroższa część) nie zmieniłoby wtedy wyniku, więc poniżej ok. 3,5% Fresnela go nie liczymy.
float screenReflectionWeight(float fresnel)
{
    return smoothstep(0.035, 0.07, fresnel);
}

// Kierunek promienia odbicia w pikselu przebiegu odbić i waga odbicia (0 - promienia nie warto liczyć).
float reflectionRay(FragmentInput input, float4 fragCoord, out float3 ray)
{
    ray = float3(0.0, 1.0, 0.0);
    const float3 V = normalize(push.cameraPosition.xyz - input.worldPos);
    // Najpierw najtańszy test: patrząc stromo w dół (kamera RTS) nawet najbardziej pochylona normalna odbić (do ok.
    // 25 stopni) nie da Fresnela, przy którym liczymy promień - wychodzimy przed odczytem głębokości i map fal.
    const float steepestNdotV = cos(min(acos(saturate(V.y)) + 0.44, 1.5707963));
    if (screenReflectionWeight(waterFresnel(steepestNdotV)) <= 0.0) return 0.0;

    // Woda zasłonięta przez scenę (teren przed nią) - tafla i tak jej nie pokaże.
    const float2 screenUV = fragCoord.xy * float2(screenTexelX, screenTexelY) * 2.0;
    bool validScene;
    const float3 scenePos = sceneWorldPosition(screenUV, push.sceneDepthIndex, validScene);
    if (validScene && viewDepthOf(scenePos) < viewDepthOf(input.worldPos) - 0.5) return 0.0;

    float3 N, Nr;
    surfaceNormals(sampleWaveNormal(input.gridPos), V, N, Nr);
    const float weight = screenReflectionWeight(waterFresnel(saturate(dot(Nr, V))));
    if (weight <= 0.0) return 0.0;
    // Promień z normalnej jeszcze bardziej spłaszczonej: brzeg odbity w każdej fali z osobna rozpadał się
    // na pojedyncze kolorowe plamki rozrzucone po morzu; spokojniejszy kierunek daje odbicie w jednym pasie przy brzegu.
    float3 Ns = normalize(lerp(Nr, float3(0.0, 1.0, 0.0), 0.6));
    if (dot(Ns, V) < 0.02) Ns = normalize(Ns + V * (0.02 - dot(Ns, V)));
    ray = reflect(-V, Ns);
    return weight;
}

// Przebieg odbić (połowa rozdzielczości, przed taflą): kolor sceny odbitej x pewność i pewność trafienia.
float4 reflectionMain(FragmentInput input, float4 fragCoord : SV_Position) : SV_Target0
{
    float3 ray;
    const float weight = reflectionRay(input, fragCoord, ray);
    if (weight <= 0.0) return float4(0.0, 0.0, 0.0, 0.0);
    float confidence;
    const float3 color = traceScreenReflection(input.worldPos, ray, push.slopeIndex.w, push.sceneDepthIndex, confidence);
    confidence *= weight;
    return float4(color * confidence, confidence);
}

// Przebieg odbić z RT: najpierw tani promień po obrazie, a gdzie nie ma on pewnego trafienia (odbite miejsce leży poza
// kadrem albo za czymś) - promień w BVH sceny. Obraz ma dokładny kolor powierzchni, więc tam, gdzie wystarcza, wygrywa;
// przy krawędzi ekranu jedno płynnie przechodzi w drugie. Pudło w BVH - niebo, jak bez RT.
float4 reflectionRtMain(FragmentInput input, float4 fragCoord : SV_Position) : SV_Target0
{
    float3 ray;
    const float weight = reflectionRay(input, fragCoord, ray);
    if (weight <= 0.0) return float4(0.0, 0.0, 0.0, 0.0);
    float confidence = 0.0;
    float3 color = float3(0.0, 0.0, 0.0);
    if (push.slopeIndex.w != kNoImage)
        color = traceScreenReflection(input.worldPos, ray, push.slopeIndex.w, push.sceneDepthIndex, confidence);
    if (confidence < 1.0 && ray.y > 0.0)
    {
        const float depth = viewDepthOf(input.worldPos);
        // Odbić w wodzie nie uśrednia się w czasie - bez losowania świateł (averaged = false, ziarno nieużywane).
        // Niebo na trafieniu pełne - nad wodą jest otwarta przestrzeń.
        uint seed = 0u;
        const RayRadiance hit = traceRadiance(input.worldPos + float3(0.0, rayBias(depth), 0.0), ray, clusterFar * 2.0,
                                              terrainSkipDistance(depth), 3.0, 1.0, false, seed);
        if (hit.distance >= 0.0)
        {
            // Obraz sceny ma już mgłę odległości i mgłę wojny - trafienie dostaje takie same.
            const float3 traced = applyAtmosphere(limitedSky(hit.color), input.worldPos + ray * hit.distance);
            color = lerp(traced, color, confidence);
            confidence = 1.0;
        }
    }
    confidence *= weight;
    return float4(color * confidence, confidence);
}

// Shader pikseli: optyka wody - załamanie z kolorem głębiny, odbicie (SSR + niebo), odblask słońca, piana.
float4 fragmentMain(FragmentInput input, float4 fragCoord : SV_Position) : SV_Target0
{
    const uint colorIndex = push.slopeIndex.w;
    const uint depthIndex = push.sceneDepthIndex;

    const float3 toCamera = push.cameraPosition.xyz - input.worldPos;
    const float distanceToCamera = length(toCamera);
    const float3 V = toCamera / max(distanceToCamera, 0.0001);

    // Kolejność nie jest przypadkowa: składniki koloru trafiają do result od razu po policzeniu, żeby naraz żyło jak najmniej liczb -
    // tylko wtedy karta zmieści w rejestrach 16 pikseli (doc/2_renderer/14_wydajnosc.md). Najpierw cienie słońca i lamp: potrzebują samego położenia.
    const float3 up = float3(0.0, 1.0, 0.0);
    const PointShadows shadows = shadowsForLighting(globalShadowMap, globalShadowSampler, input.worldPos, up, true);

    // ---- Normalna z map fal ----
    const float footprint = max(length(fwidth(input.gridPos)), 0.001);
    const WaveFootprint sparkleFootprint = waveFootprint(input.gridPos, kSlopeAnisotropy);
    const WaveSample waves = sampleWaves(input.gridPos);
    float3 N, Nr;
    surfaceNormals(waves.normal, V, N, Nr);
    const float heightScale = max(push.cascadeLength.w, 0.001);
    // Przesunięcie obrazu pod wodą rośnie z nachyleniem fali; daleko od kamery - mniejsze.
    const float2 refractionOffset = N.xz * (0.03 * saturate(30.0 / distanceToCamera + 0.2));
    // Odblask: im bardziej wzburzone morze, tym szerzej rozsypany (wiele fal ustawionych jak lustro do światła).
    // Normalna mniej spłaszczona niż w odbiciu nieba, a nachylenia, których w niej nie ma (spłaszczenie i fale mniejsze
    // od piksela - z daleka wszystkie), trafiają do chropowatości. GGX: alfa^2 = 2 x wariancja nachyleń, alfa = roughness^2.
    // Blisko normalna jest prawie pełna, a chropowatość mała - blask rozpada się na ostre iskry na drobnych falach.
    const float glintBlur = smoothstep(0.02, 0.25, footprint);
    float3 glintNormal = lerp(Nr, N, lerp(0.9, 0.5, glintBlur));
    // Dalej iskry byłyby mniejsze od piksela, a na gładkiej tafli ich nie ma - wtedy bez odczytu mapy.
    if (glintBlur < 1.0 && push.mirror < 1.0)
    {
        const float2 sparkle = sparkleSlope(input.gridPos, sparkleFootprint) * (1.0 - glintBlur);
        glintNormal -= float3(sparkle.x, 0.0, sparkle.y);
    }
    glintNormal = normalize(glintNormal);
    const float hiddenWaves = lerp(lerp(0.03, 0.12, glintBlur), 0.8, smoothstep(0.05, 2.0, footprint));
    const float glintAlpha = sqrt(0.0009 + 2.0 * hiddenWaves * push.slopeDeviation * push.slopeDeviation);
    const float glintRoughness = sqrt(min(glintAlpha, 1.0));

    // ---- Odbicie: scena (SSR z przebiegu w połowie rozdzielczości), dalej niebo ----
    const float2 screenUV = fragCoord.xy * float2(screenTexelX, screenTexelY);
    const float fresnel = waterFresnel(saturate(dot(Nr, V)));
    // Dalekie fale są mniejsze od piksela - widać średnią z wielu nachyleń, czyli "chropowatą" taflę.
    const float roughness = clamp(0.12 + footprint * 0.1, 0.12, 0.5);
    float3 result = skyReflection(reflect(-V, Nr), roughness * 6.0) * fresnel;
    if (push.displacementIndex.w != kNoImage)
    {
        const float4 screenReflection = textures[push.displacementIndex.w].SampleLevel(globalSampler, screenUV, 0);
        result = result * (1.0 - saturate(screenReflection.a)) + screenReflection.rgb * fresnel;
    }

    // ---- Światło: słońce (pierwsze światło kierunkowe), lampy i światło nieba ----
    // waterIllumination - światło, które wpada w wodę i rozprasza się w jej toni (kolor głębiny) - jak rozproszone światło powierzchni
    // matowej w pbr.slang (słońce / pi + lampy + otoczenie); tak samo oświetlona jest piana.
    float3 waterIllumination = ambientLight(up);
    if (directionalLightCount > 0u)
    {
        const float3 L = sceneLights[0].direction.xyz;
        const float4 color = sceneLights[0].color;
        const float3 sunColor = color.rgb * (color.w * shadows.sun * smoothstep(-0.02, 0.08, L.y));
        waterIllumination += sunColor * (saturate(L.y) / 3.14159265);
        result += sunColor * lightSpecular(glintNormal, V, L, glintRoughness);
        // Prześwit słońca przez grzbiety fal patrząc pod słońce (cienka woda na grzbiecie świeci zielonkawo).
        const float towardsSun = saturate(dot(-V, L));
        const float backLight = towardsSun * towardsSun * towardsSun * towardsSun * saturate(waves.height / (2.5 * heightScale) + 0.3);
        result += float3(0.04, 0.16, 0.13) * sunColor * (backLight * 0.25 * (1.0 - fresnel));
    }
    addLocalLightsOnWater(input.worldPos, glintNormal, V, glintRoughness, shadows.lamps, waterIllumination, result);

    // ---- Załamanie: co widać pod taflą i przez ile wody ----
    const float surfaceDepth = viewDepthOf(input.worldPos);

    // Próbka przed taflą (np. brzeg ponad wodą) nie może
    // trafić do załamania - wtedy bierzemy obraz bez przesunięcia (ten jest zawsze za taflą - test głębokości).
    // Pół piksela od krawędzi obrazu: sampler powtarza teksturę, więc na samym brzegu domieszałby przeciwległy (niebo).
    // UV ekranu liczone drugi raz (środek piksela inną drogą): pierwsze nie musi czekać w rejestrach przez pętlę lamp.
    const float2 backgroundUV = (float2(uint2(fragCoord.xy)) + 0.5) * float2(screenTexelX, screenTexelY);
    const float2 halfTexel = 0.5 * float2(screenTexelX, screenTexelY);
    float2 refractUV = clamp(backgroundUV + refractionOffset, halfTexel, 1.0 - halfTexel);
    bool validBottom;
    float3 bottomPos = sceneWorldPosition(refractUV, depthIndex, validBottom);
    if (validBottom && viewDepthOf(bottomPos) < surfaceDepth)
    {
        refractUV = backgroundUV;
        bottomPos = sceneWorldPosition(refractUV, depthIndex, validBottom);
    }
    const float3 refracted = textures[colorIndex].SampleLevel(globalSampler, refractUV, 0).rgb;

    // Grubość wody: odległość od tafli do dna wzdłuż promienia widoku + droga światła od powierzchni do dna.
    // Brak dna (niebo za wodą przy horyzoncie) = otwarte morze.
    float viewThickness = 200.0;
    float verticalDepth = 200.0;
    if (validBottom)
    {
        viewThickness = max(distance(input.worldPos, bottomPos), 0.0);
        verticalDepth = input.worldPos.y - bottomPos.y;
    }
    const float lightPath = viewThickness + max(verticalDepth, 0.0);
    // Woda pochłania (i rozprasza) najpierw czerwień, potem zieleń - płycizna turkusowa, głębia granatowa. Dno
    // głębsze niż ok. 15 m prawie znika - dzięki temu koniec terenu pod wodą (dalej "nie ma dna") nie odcina się.
    const float3 transmittance = waterTransmittance(lightPath);
    result += (refracted * transmittance + kWaterAlbedo * waterIllumination * (1.0 - transmittance)) * (1.0 - fresnel);

    // ---- Piana: na grzbietach, które się łamią (tafla mocno ściśnięta), i przy samym brzegu ----
    // Najpierw pokrycie - ile piany jest w tym miejscu (największe z trzech źródeł), potem wspólny wzór (foamLace).
    // Próg ściśnięcia liczy CPU (crestFoamThreshold): im silniejszy wiatr, tym więcej grzbietów go przekracza.
    float coverage = smoothstep(push.foamStart, push.foamStart + push.foamWidth, waves.foam);
    if (push.foamStreaks > 0.0)
        coverage = max(coverage, windStreaks(input.gridPos - push.foamDrift, footprint) * push.foamStreaks * 0.75);
    // Brzeg: zwarta piana na samej krawędzi wody, dalej coraz rzadsza koronka - do głębokości kShoreFoamDepth.
    // Pasy fal przyboju biegną ku płytszej wodzie (faza rośnie z czasem i z głębokością), szum łamie ich równe linie.
    const float shoreDepth = verticalDepth + waves.height * 0.3;
    if (validBottom && verticalDepth > -0.3 && shoreDepth < kShoreFoamDepth)
    {
        const float nearness = 1.0 - saturate(shoreDepth / kShoreFoamDepth);
        const float surf = 0.5 + 0.5 * sin(push.time * 1.3 + shoreDepth * 7.0 + valueNoise2(input.gridPos * 0.15) * 9.0);
        coverage = max(coverage, nearness * nearness * lerp(0.4, 1.0, surf));
    }
    // Wzór jest drogi (dwa szumy komórkowe) - liczony tylko tam, gdzie piana jest.
    float foam = 0.0;
    if (coverage > 0.01)
        foam = foamLace(input.gridPos, coverage, footprint) * smoothstep(0.01, 0.1, coverage);
    // Piana jest biała - bierze tylko jasność oświetlenia, nie jego barwę (samo niebo zabarwiłoby ją na szaroniebiesko).
    // Gra bez światła kierunkowego oświetla scenę inaczej (samo otoczenie) - wtedy piana nie może być ciemniejsza
    // od piasku pod nią, więc jasność bierzemy też z obrazu sceny za taflą.
    const float3 luminanceWeights = float3(0.2126, 0.7152, 0.0722);
    float3 sceneBehind = float3(0.0, 0.0, 0.0);   // na otwartym morzu nic nie ma za taflą - bez odczytu
    if (validBottom) sceneBehind = textures[colorIndex].SampleLevel(globalSampler, backgroundUV, 0).rgb;
    const float foamLight = max(dot(waterIllumination, luminanceWeights), dot(sceneBehind, luminanceWeights) * 1.15);
    const float3 foamColor = float3(0.9, 0.92, 0.93) * foamLight;
    result = lerp(result, foamColor, foam);

    // Brzeg: gdzie wody prawie nie ma (grzbiet fali nad piaskiem), tafla płynnie przechodzi w samą scenę -
    // bez twardej krawędzi i bez kolorowych trójkątów.
    if (validBottom)
    {
        const float edgeFade = smoothstep(0.0, 0.25, viewThickness);
        result = lerp(sceneBehind, result, edgeFade);
    }

    // Mgła odległości i mgła wojny - ta sama funkcja co dla reszty sceny.
    result = applyAtmosphere(result, input.worldPos);
    return float4(result, 1.0);
}

// =====================================================================================
// Kamera pod wodą (OceanRenderer wybiera te przebiegi, gdy kamera jest niżej niż tafla w tym miejscu):
// 1. mgła wody na cały ekran - dwa przebiegi z mieszaniem sprzętowym: underwaterAbsorbMain mnoży obraz przez
//    przepuszczalność (każdy kanał osobno - czerwień ginie najszybciej), underwaterScatterMain dodaje światło
//    rozproszone w toni; jeden przebieg z mieszaniem alfa umiałby tylko jedną przepuszczalność dla trzech kanałów,
// 2. tafla od spodu (underwaterMain): przez "okno Snella" widać świat nad wodą, dalej od pionu tafla odbija
//    całkowicie głębinę (całkowite wewnętrzne odbicie).
// =====================================================================================

// Światło z góry słabnie z głębokością wolniej niż obraz na tej samej drodze: promień rozproszony w wodzie psuje obraz,
// ale w większości dalej niesie światło w dół. Tyle metrów drogi obrazu odpowiada metrowi głębokości.
static const float kDepthLightPath = 0.35;

// Światło wpadające w wodę od góry (słońce bez cienia + niebo), jak waterIllumination w fragmentMain.
float3 waterSurfaceIllumination()
{
    float3 light = ambientLight(float3(0.0, 1.0, 0.0));
    if (directionalLightCount > 0u)
    {
        const LightData sun = sceneLights[0];
        const float3 L = sun.direction.xyz;
        light += sun.color.rgb * sun.color.w * smoothstep(-0.02, 0.08, L.y) * (saturate(L.y) / 3.14159265);
    }
    return light;
}

// Jasność toni widzianej od środka względem koloru wody z góry: z góry widać tylko światło zawrócone w stronę
// powierzchni, a pod wodą patrzymy w poprzek strumienia światła płynącego z góry - toń jest jaśniejsza.
static const float kUnderwaterBrightness = 3.0;

// Kolor toni w kierunku dir z głębokości kamery: światło z góry słabnie z głębokością (czerwień najszybciej), więc
// im głębiej, tym ciemniej i bardziej niebiesko; patrząc w górę toń jest jaśniejsza niż patrząc w dół. To kolor, do
// którego dąży mgła wody na dużej odległości (a także głębina odbita w tafli od spodu - bez szwu na horyzoncie).
float3 underwaterScatterColor(float3 dir)
{
    const float cameraDepth = max(push.cameraSurface - push.cameraPosition.y, 0.0);
    const float towardsLight = 1.0 + 0.6 * dir.y;
    return kWaterAlbedo * waterSurfaceIllumination() * waterTransmittance(cameraDepth * kDepthLightPath) * kUnderwaterBrightness *
           towardsLight;
}

// Przepuszczalność wody na drodze do punktu sceny w pikselu: odległość od kamery + droga światła z powierzchni do
// punktu (głęboko leżące dno jest ciemniejsze). Piksel bez sceny (pustka za daleką wodą) - sama toń.
// viewDir - kierunek od kamery przez piksel (do koloru toni).
float3 underwaterTransmittance(float2 uv, out float3 viewDir)
{
    // Kierunek z punktu w połowie zakresu głębokości: piksel bez sceny ma głębokość 1 - punkt w nieskończoności
    // (w = 0) dałby kierunek NaN i czarny piksel.
    const float4 middle = mul(invViewProj, float4(uv * 2.0 - 1.0, 0.5, 1.0));
    viewDir = normalize(middle.xyz / middle.w - push.cameraPosition.xyz);
    bool valid;
    const float3 scenePos = sceneWorldPosition(uv, push.sceneDepthIndex, valid);
    if (!valid) return float3(0.0, 0.0, 0.0);
    const float depth = max(push.waterLevel - scenePos.y, 0.0);
    return waterTransmittance(distance(scenePos, push.cameraPosition.xyz) + depth * kDepthLightPath);
}

struct FullscreenOutput
{
    float4 position : SV_Position;
    [[vk::location(0)]] float2 uv : TEXCOORD0;
};

// Trójkąt na cały ekran bez bufora wierzchołków (wierzchołki 0,1,2 -> UV (0,0), (2,0), (0,2)), jak w fog_composite.
FullscreenOutput fullscreenVertexMain(uint vid : SV_VertexID)
{
    FullscreenOutput o;
    o.uv = float2((vid << 1) & 2, vid & 2);
    o.position = float4(o.uv * 2.0 - 1.0, 0.0, 1.0);
    return o;
}

// Mgła wody, przebieg 1: wynik = obraz x przepuszczalność (mieszanie: źródło x 0 + cel x kolor źródła).
float4 underwaterAbsorbMain(FullscreenOutput input) : SV_Target0
{
    float3 viewDir;
    return float4(underwaterTransmittance(input.uv, viewDir), 1.0);
}

// Mgła wody, przebieg 2: wynik = obraz + światło rozproszone w toni na tej drodze (mieszanie z alfą 0 = dodawanie).
float4 underwaterScatterMain(FullscreenOutput input) : SV_Target0
{
    float3 viewDir;
    const float3 transmittance = underwaterTransmittance(input.uv, viewDir);
    return float4(underwaterScatterColor(viewDir) * (1.0 - transmittance), 0.0);
}

// Tafla widziana od spodu. Promień z wody do powietrza łamie się od pionu (prawo Snella, n = 1,33): do ok. 49 stopni
// od normalnej wychodzi nad wodę (widać świat nad taflą - kopia sceny z przesunięciem od fal), dalej odbija się
// w całości (tafla jest lustrem odbijającym głębinę). Na końcu mgła wody na drodze kamera - tafla.
float4 underwaterMain(FragmentInput input, float4 fragCoord : SV_Position) : SV_Target0
{
    const float3 toCamera = push.cameraPosition.xyz - input.worldPos;
    const float distanceToCamera = length(toCamera);
    const float3 V = toCamera / max(distanceToCamera, 0.0001);

    // Normalna skierowana w dół (do kamery pod wodą); przy samej tafli patrzymy na nią z ukosa - normalna
    // odwrócona od kamery dawałaby czarne piksele, tak jak z góry.
    float3 N = -sampleWaveNormal(input.gridPos);
    if (dot(N, V) < 0.02) N = normalize(N + V * (0.02 - dot(N, V)));
    const float cosIncident = saturate(dot(N, V));

    // Kąt po stronie powietrza: sin(t) = 1,33 sin(i). Powyżej kąta granicznego nic nie wychodzi z wody.
    const float sinTransmitted2 = 1.33 * 1.33 * (1.0 - cosIncident * cosIncident);
    float fresnel = 1.0;
    float3 above = float3(0.0, 0.0, 0.0);
    if (sinTransmitted2 < 1.0)
    {
        // Fresnel z kąta po stronie rzadszego ośrodka (Schlick dla wyjścia z wody), łagodnie do 1 przy kącie granicznym.
        const float cosTransmitted = sqrt(1.0 - sinTransmitted2);
        fresnel = 0.02 + 0.98 * pow(1.0 - cosTransmitted, 5.0);
        const float2 screenUV = fragCoord.xy * float2(screenTexelX, screenTexelY);
        const float2 refractUV = saturate(screenUV - N.xz * 0.05 * saturate(30.0 / distanceToCamera + 0.2));
        above = textures[push.slopeIndex.w].SampleLevel(globalSampler, refractUV, 0).rgb;
    }
    // Odbita głębina: tafla jak lustro pokazuje toń w kierunku odbitym (w dół - ciemniejszą).
    const float3 depthColor = underwaterScatterColor(reflect(-V, N));
    float3 result = lerp(above, depthColor, fresnel);

    // Mgła wody między kamerą a taflą.
    const float3 transmittance = waterTransmittance(distanceToCamera);
    result = result * transmittance + underwaterScatterColor(-V) * (1.0 - transmittance);
    return float4(result, 1.0);
}
