import shared.lighting.light_types;

import shared.frame.globals;              // UBO klatki, tablica tekstur bindless i jej sampler (wspólne dla wszystkich shaderów)
import shared.math.noise;                // szum wartości i fbm (chmury)
import shared.sky.atmosphere_scatter;   // rozpraszanie Rayleigha i Mie - to samo co atmosfera planet w 13_space
import shared.sky.night_sky;            // gwiazdy, droga mleczna i tarcza słońca - to samo co niebo kosmosu
import shared.math.cube_map;             // kierunki ścian mapy otoczenia (przechwycenie nieba do odbić IBL)
import shared.frame.bindless;
import shared.frame.shader_variant;

// Niebo jest liczone z fizyki, a nie z tabeli kolorów pór dnia: kamera stoi na planecie otoczonej atmosferą, a kolor
// każdego piksela to światło słońca rozproszone w powietrzu po drodze (Rayleigh - błękit, Mie - poświata wokół słońca).
// Świt, zachód i noc wynikają same z położenia słońca. Gdy niebo ciemnieje, prześwitują przez nie gwiazdy.

struct SkydomePushConstants
{
    float4 cameraPosition;  // xyz - pozycja kamery, w - ekspozycja (kolor = 1 - exp(-światło * ekspozycja))
    float time;             // Czas gry (animacja chmur)
    uint cloudDetail;       // Dokładność chmur: 2 pełna, 1 bez drobnych kłębów, 0 sam kształt (poziom jakości grafiki)
    float cloudCoverage;    // Zachmurzenie [0.0 (czyste niebo) - 1.0 (całkowite zachmurzenie)]
    float cloudDrift;       // Droga chmur z wiatrem (suma prędkość x czas, liczy CPU)
    float cloudSpeed1;      // Prędkość wiatru warstwy chmur 2
    float cloudScale0;      // Skala chmur warstwy 1
    float cloudScale1;      // Skala chmur warstwy 2
    float sunDirX;          // Kierunek do słońca
    float sunDirY;
    float sunDirZ;
    float sunRadius;        // Promień kątowy tarczy słońca [rad]
    float sunIntensity;     // Natężenie słońca w rachunku rozpraszania
    float4 atmosphere;      // x - promień planety [m], y - grubość atmosfery, z - skala wysokości, w - rozpraszanie Mie
    float4 rayleighG;       // rgb - rozpraszanie Rayleigha [1/m], w - kierunkowość Mie
    float4 skyMisc;         // x - jasność gwiazd, y - wysokość kamery nad poziomem 0 [m], z - jasność drogi mlecznej, w - metry na jednostkę
    float4 cloudParams;     // x - burza 0..1, y - ilość cirrusów, z - wysokość chmur nad poziomem 0 [jednostki], w - indeks głębokości sceny (przebieg 2)
    uint captureFace;       // 0 - widok kamery; 1..6 - ściana mapy otoczenia (renderer_ibl.cpp), kierunek z cubeFaceDirection
    uint skyLutIndex;       // indeks tablicy nieba w textures[] (0xFFFFFFFF - jeszcze jej nie ma, liczymy wprost)
    uint cloudLatticeIndex; // tekstury szumu chmur w textures[] (object/cloud_noise.h)
    uint cloudCellsIndex;
};
[[vk::push_constant]] ConstantBuffer<SkydomePushConstants> push;

// =====================================================================================
// CHMURY. Każda warstwa to cienka powłoka na stałej wysokości nad zakrzywioną ziemią: promień patrzenia przecinamy z nią
// i w punkcie przecięcia pytamy szum o gęstość. Dzięki temu chmury maleją ku horyzontowi (perspektywa), a nie są
// rozciągniętą teksturą kopuły.
//   cumulusy - kłęby: fbm ze zniekształconą dziedziną (kształt plamy) + szum komórkowy (kopułki na brzegach),
//   cirrusy  - wysokie smugi lodu: szum mocno rozciągnięty wzdłuż wiatru,
//   burza    - gęstsze, grubsze chmury z ciemnym spodem i błyskawicami.
// Oświetlenie: gęstość sprawdzamy jeszcze raz kawałek w stronę słońca - im więcej chmury po drodze, tym głębszy cień
// własny. Pod słońce brzegi świecą (rozpraszanie do przodu, "srebrna podszewka").
// =====================================================================================

// Szum chmur z tekstur policzonych raz na CPU (object/cloud_noise.h) - te same wzory co valueNoise2, fbm2 i smoothWorley2
// z noise.slang, ale bez liczenia losowych wartości w każdym pikselu (kilkadziesiąt takich na piksel chmury).
static const float kCloudLattice = 256.0;   // węzłów na bok tekstury siatki
static const float kCloudCellTile = 32.0;   // komórek na bok tekstury kłębów

// Szum wartości 0..1: cztery węzły jednym odczytem (Gather), gładka interpolacja w shaderze - dokładna także wtedy, gdy
// jedna komórka zajmuje pół ekranu (filtr tekstury ma tylko 256 stopni i dawałby widoczne schodki).
float cloudNoise(float2 p)
{
    const float2 i = floor(p);
    float2 f = p - i;
    f = f * f * (3.0 - 2.0 * f);
    // Punkt styku czterech tekseli; kolejność Gather: (0,1) (1,1) (1,0) (0,0).
    const float4 v = textures[push.cloudLatticeIndex].GatherRed(globalSampler, (i + 1.0) / kCloudLattice);
    return lerp(lerp(v.w, v.z, f.x), lerp(v.x, v.y, f.x), f.y);
}

// Suma oktaw - jak fbm2.
float cloudFbm(float2 p, int octaves)
{
    const float2x2 rot = float2x2(0.8, 0.6, -0.6, 0.8);
    float val = 0.0, amp = 0.5, freq = 1.0;
    for (int i = 0; i < octaves; i++)
    {
        val += amp * cloudNoise(p * freq);
        freq *= 2.3;
        amp *= 0.5;
        p = mul(p, rot) * 1.3;
    }
    return val;
}

// Gładki szum komórkowy - jak smoothWorley2(p, 6).
float cloudCells(float2 p)
{
    return textures[push.cloudCellsIndex].SampleLevel(globalSampler, p / kCloudCellTile, 0).r;
}

// Zniekształcenie dziedziny cumulusów: punkt uv warstwy (jednostki = skala chmur) przesunięty wolnozmiennym szumem -
// kręte, nieregularne plamy zamiast okrągłych. Powoli się zmienia w czasie t (chmury "żyją").
float2 cumulusWarp(float2 uv, float t)
{
    const int octaves = push.cloudDetail == 0u ? 2 : 4;
    float2 warp = float2(cloudFbm(uv * 0.6 + float2(t * 0.003, 1.7), octaves), cloudFbm(uv * 0.6 + float2(5.2, t * 0.002), octaves));
    return uv + (warp - 0.5) * 0.55;
}

// Gęstość cumulusów 0..1 w punkcie q po zniekształceniu (cumulusWarp). coverage - zachmurzenie, storm - burza.
float cumulusDensity(float2 q, float coverage, float storm)
{
    float shape = cloudFbm(q * 0.8, 5);                                   // duże formy
    float cov = saturate(coverage + storm * 0.3);
    if (cov <= 0.0) return 0.0;   // czyste niebo
    float threshold = lerp(0.70, 0.32, cov);
    float gain = (1.6 + storm * 1.6) / (1.0 - threshold);
    // Kłęby i kopułki (szum komórkowy - najdroższa część) dodają do kształtu najwyżej 0,34. Gdy sam kształt przesądza
    // wynik - za mały nawet z pełnymi kłębami albo tak duży, że gęstość i bez nich dochodzi do 1 - wynik jest ten sam
    // bez ich liczenia. W czystym niebie i we wnętrzu chmur to większość pikseli.
    float base = shape * 0.66;
    if (base + 0.34 <= threshold) return 0.0;
    if ((base - threshold) * gain >= 1.0) return smoothstep(0.0, 0.1, cov);
    // Słabsza karta dostaje zamiast niego średnią jego wartość.
    float billow = 0.6, puffs = 0.6;
    if (push.cloudDetail >= 1u) billow = saturate(1.0 - cloudCells(q * 2.2 + 3.1));  // kłęby (gładkie kopułki)
    if (push.cloudDetail >= 2u) puffs = saturate(1.0 - cloudCells(q * 5.3 + 7.7));   // drobne kopułki na brzegach
    float n = base + billow * 0.24 + puffs * 0.10;
    float d = saturate((n - threshold) * gain);
    // Sam próg przepuszcza przy zerowym zachmurzeniu pojedyncze kłęby - poniżej 0,1 chmury rzedną do zera.
    return d * d * (3.0 - 2.0 * d) * smoothstep(0.0, 0.1, cov);   // miękki brzeg
}

// Gęstość cirrusów 0..1: smugi rozciągnięte wzdłuż wiatru (oś x), poszarpane drobniejszym szumem.
float cirrusDensity(float2 uv, float t)
{
    float2 s = float2(uv.x * 0.25, uv.y * 2.2);
    float streak = cloudFbm(s + cloudFbm(s * 0.7 + t * 0.002, 3) * 1.6, 5);
    float holes = cloudFbm(uv * 0.5 + 9.0, 3);
    return saturate((streak - 0.52) * 3.2) * smoothstep(0.35, 0.6, holes);
}

// Warstwa chmur to powłoka kuli o promieniu curve + altitude, której szczyt leży na wysokości altitude [jednostki
// świata, nad poziomem 0]. Środek kuli jest zawsze pod kamerą (kopuła "idzie" za kamerą w poziomie), ale wysokość
// warstwy jest stała - gdy kamera się wznosi, zbliża się do chmur, a nad nimi widzi je od góry.
// grazing - jak bardzo skośnie promień przecina warstwę (0 - stycznie, 1 - prostopadle).
bool cloudLayerHit(float3 dir, float altitude, float curve, out float3 pos, out float t, out float grazing)
{
    float3 center = float3(0.0, -curve - push.cameraPosition.y, 0.0);   // względem kamery
    float radius = curve + altitude;
    float t0, t1;
    pos = float3(0, 0, 0);
    t = 0.0;
    grazing = 0.0;
    if (!sphereHit(center, radius, dir, t0, t1)) return false;
    // Kamera pod warstwą (wewnątrz kuli) - promień wychodzi przez powłokę (t1); nad warstwą - trafia ją z góry (t0).
    bool inside = dot(center, center) < radius * radius;
    t = inside ? t1 : t0;
    if (t <= 0.0) return false;
    // Ziemia (kula poziomu 0 o tej samej krzywiźnie) zasłania chmury za horyzontem. Z wysoka horyzont ziemi leży poniżej
    // poziomu oczu, a warstwa chmur zakrzywia się razem z nią - chmury schodzą aż do niego (dawniej urywały się na poziomie
    // oczu i zostawał pas pustego nieba). Nisko oba horyzonty prawie się pokrywają.
    float g0, g1;
    if (sphereHit(center, curve, dir, g0, g1) && g0 > 0.0 && g0 < t) return false;
    pos = push.cameraPosition.xyz + dir * t;
    grazing = abs(dot(normalize(dir * t - center), dir));
    return true;
}

// Faza Henyeya-Greensteina: ile światła rozprasza się pod kątem (g > 0 - do przodu, czyli pod słońce).
float phaseHG(float cosA, float g)
{
    float g2 = g * g;
    return 0.0795775 * (1.0 - g2) / pow(max(1e-4, 1.0 + g2 - 2.0 * g * cosA), 1.5);
}

// Niebo rysujemy jednym trójkątem na cały ekran (bez geometrii kopuły): kierunek patrzenia liczymy dla każdego piksela
// z macierzy kamery. Dawna kopuła była siatką nad kwadratem i w narożnikach nie schodziła pod horyzont - prześwitywało
// czarne tło. Teraz niebo jest w każdym kierunku, także w dół.
struct VertexOutput
{
    float4 position : SV_Position;
    [[vk::location(0)]] float2 ndc : TEXCOORD0;
    // Światło słońca po przejściu przez powietrze - zależy tylko od klatki, więc liczy je raz shader wierzchołków, nie każdy piksel.
    [[vk::location(1)]] nointerpolation float3 sunLight : TEXCOORD1;    // na wysokości kamery (tarcza słońca)
    [[vk::location(2)]] nointerpolation float3 cloudSun : TEXCOORD2;    // na wysokości cumulusów
    [[vk::location(3)]] nointerpolation float3 highSun : TEXCOORD3;     // na wysokości cirrusów
};

struct FragmentInput
{
    float4 position : SV_Position;
    [[vk::location(0)]] float2 ndc : TEXCOORD0;
    // Światło słońca po przejściu przez powietrze - zależy tylko od klatki, więc liczy je raz shader wierzchołków, nie każdy piksel.
    [[vk::location(1)]] nointerpolation float3 sunLight : TEXCOORD1;    // na wysokości kamery (tarcza słońca)
    [[vk::location(2)]] nointerpolation float3 cloudSun : TEXCOORD2;    // na wysokości cumulusów
    [[vk::location(3)]] nointerpolation float3 highSun : TEXCOORD3;     // na wysokości cirrusów
};

// Powietrze planety z push constants (kamera na wysokości skyMisc.y nad poziomem 0).
AtmosphereLayer skyAir()
{
    AtmosphereLayer air;
    air.radius = push.atmosphere.x;
    air.height = push.atmosphere.y;
    air.scaleHeight = push.atmosphere.z;
    air.mie = push.atmosphere.w;
    air.rayleigh = push.rayleighG.rgb;
    air.mieG = push.rayleighG.w;
    air.center = float3(0.0, -(air.radius + push.skyMisc.y), 0.0);
    return air;
}

// Trójkąt na cały ekran na samym końcu zakresu głębokości - niebo widać tylko tam, gdzie nic nie narysowano.
VertexOutput vertexMain(uint vid : SV_VertexID)
{
    VertexOutput o;
    float2 uv = float2((vid << 1) & 2, vid & 2);
    o.ndc = uv * 2.0 - 1.0;
    // Na samym końcu zakresu głębi: teren i obiekty zasłaniają niebo (test LESS_OR_EQUAL, niebo nie zapisuje głębi).
    o.position = float4(o.ndc, 0.999999, 1.0);
    const AtmosphereLayer air = skyAir();
    const float sunY = normalize(float3(push.sunDirX, push.sunDirY, push.sunDirZ)).y;
    // Słońce widziane z wysokości chmur: tam zachodzi później niż przy ziemi, więc o zmierzchu chmury jeszcze świecą
    // pomarańczowo, gdy na dole jest już szaro.
    const float cloudAltitude = push.skyMisc.y + push.cloudParams.z * max(push.skyMisc.w, 1e-4);
    o.sunLight = sunTransmittance(air, push.skyMisc.y, sunY);
    o.cloudSun = sunTransmittance(air, cloudAltitude, sunY + 0.03) * smoothstep(-0.14, 0.04, sunY) * 1.3;
    o.highSun = sunTransmittance(air, push.skyMisc.y + 9000.0, sunY) * smoothstep(-0.16, 0.02, sunY);
    return o;
}

// Gdzie promień z kamery trafia w planetę (1e12 - nie trafia, widać niebo aż do końca atmosfery).
float groundDistance(AtmosphereLayer air, float3 dir)
{
    float g0, g1;
    return (sphereHit(air.center, air.radius, dir, g0, g1) && g0 > 0.0) ? g0 : 1e12;
}

// Kolor nieba w kierunku dir liczony wprost: rozpraszanie w atmosferze (24 kroki wzdłuż promienia), po ekspozycji.
// Drogie - na ekranie używamy tablicy nieba (skyColor), a to liczy tylko compute wypełniający tablicę.
float3 skyColorDirect(AtmosphereLayer air, float3 dir, float3 sunDir)
{
    float3 light = float3(0, 0, 0), transmittance = float3(1, 1, 1);
    scatterAtmosphere(air, dir, groundDistance(air, dir), 0.0, sunDir, push.sunIntensity, light, transmittance);
    return 1.0 - exp(-light * push.cameraPosition.w);
}

// =====================================================================================
// TABLICA NIEBA (sky-view LUT, pomysł z "A Scalable and Production Ready Sky and Atmosphere" - S. Hillaire, 2020).
// Kolor nieba zależy tylko od kierunku patrzenia względem słońca (kamera i słońce są te same dla całej klatki), więc
// zamiast liczyć rozpraszanie 24 krokami dla każdego piksela ekranu, raz na klatkę wypełniamy nim mały obraz
// kSkyLutWidth x kSkyLutHeight (mainSkyLut), a piksel nieba tylko go odczytuje. Oś x: kąt w poziomie od kierunku
// słońca 0..180 stopni (niebo jest symetryczne względem pionowej płaszczyzny przez słońce, więc druga połowa jest
// zbędna). Oś y: wysokość nad horyzontem 0..90 stopni, nieliniowo (kwadrat) - przy horyzoncie barwa zmienia się
// najszybciej, tam leży najwięcej wierszy. Rozmiar = stała kSkyLut* w skydome_renderer.h.
// =====================================================================================
static const float kSkyLutWidth = 256.0;
static const float kSkyLutHeight = 128.0;
static const float kHalfPi = 1.5707963;
static const float kPiSky = 3.1415927;

// Kierunek słońca w poziomie (oś x tablicy liczy kąt od niego). Słońce w zenicie - dowolny kierunek.
float2 sunHorizontal(float3 sunDir)
{
    return dot(sunDir.xz, sunDir.xz) > 1e-8 ? normalize(sunDir.xz) : float2(1.0, 0.0);
}

// Współrzędne tablicy dla kierunku dir (dir.y >= 0). UV przycięte do środków skrajnych tekseli - wspólny sampler
// tekstur bindless powtarza obraz, bez przycięcia zenit mieszałby się z horyzontem.
float2 skyLutUv(float3 dir, float3 sunDir)
{
    float elevation = asin(saturate(dir.y));
    float v = sqrt(elevation / kHalfPi);
    float2 h = dir.xz;
    float hLen = length(h);
    float cosAz = hLen > 1e-6 ? dot(h / hLen, sunHorizontal(sunDir)) : 1.0;
    float u = acos(clamp(cosAz, -1.0, 1.0)) / kPiSky;
    float2 halfTexel = 0.5 / float2(kSkyLutWidth, kSkyLutHeight);
    return clamp(float2(u, v), halfTexel, 1.0 - halfTexel);
}

// Kierunek patrzenia dla środka teksela (x, y) tablicy - odwrotność skyLutUv.
float3 skyLutDirection(uint2 texel, float3 sunDir)
{
    float2 uv = (float2(texel) + 0.5) / float2(kSkyLutWidth, kSkyLutHeight);
    float azimuth = uv.x * kPiSky;
    float elevation = uv.y * uv.y * kHalfPi;
    float2 sunH = sunHorizontal(sunDir);
    float2 side = float2(-sunH.y, sunH.x);
    float2 h = (cos(azimuth) * sunH + sin(azimuth) * side) * cos(elevation);
    return float3(h.x, sin(elevation), h.y);
}

// Kolor nieba w kierunku dir (dir.y >= 0, po ekspozycji) - z tablicy nieba, a gdy jej jeszcze nie ma, wprost.
// tGround - gdzie promień trafia w planetę.
float3 skyColor(AtmosphereLayer air, float3 dir, float3 sunDir, out float tGround)
{
    tGround = groundDistance(air, dir);
    if (push.skyLutIndex == 0xFFFFFFFFu) return skyColorDirect(air, dir, sunDir);
    return textures[push.skyLutIndex].SampleLevel(globalSampler, skyLutUv(dir, sunDir), 0).rgb;
}

// Krzywizna warstw chmur: promień 60x wysokości chmur - warstwa prawie płaska, więc dalekie chmury ściskają się w gęsty
// pas przy horyzoncie (jak naprawdę). Dawniej 12x: warstwa szybko opadała pod poziom kamery i z gór chmury leżały na terenie.
float cloudCurve() { return push.cloudParams.z * 60.0; }

// Najbliższa odległość, w jakiej promień dir może trafić w chmury (spód warstwy od dołu albo wierzch od góry).
float nearestCloudDistance(float3 dir)
{
    float3 p;
    float t, g;
    bool above = push.cameraPosition.y > push.cloudParams.z * 1.2;
    float h = above ? push.cloudParams.z * (1.0 + 0.35 * (1.0 + push.cloudParams.x)) : push.cloudParams.z;   // wierzch albo spód
    return cloudLayerHit(dir, h, cloudCurve(), p, t, g) ? t : 1e12;
}

// Chmury wzdłuż promienia dir, tylko bliżej niż maxDist (dalej zasłania je teren). Wynik: rgb - światło chmur
// (już pomnożone przez ich krycie), a - krycie (ile tła zasłaniają). sky - kolor nieba w tym kierunku (światło
// otoczenia i zamglenie dalekich chmur), cloudSun i highSun - światło słońca na wysokości cumulusów i cirrusów.
float4 cloudLayers(float3 dir, float3 sunDir, float3 cloudSun, float3 highSun, float3 sky, float maxDist)
{
    float storm = push.cloudParams.x;
    float curve = cloudCurve();
    float cosSun = dot(dir, sunDir);
    // Światło nieba na chmurach: kolor nieba w tym kierunku plus odrobina nocnej poświaty.
    float3 skyAmbient = sky * 0.65 + float3(0.008, 0.009, 0.014);
    float2 wind = float2(1.0, 0.35) * push.cloudDrift * 6.0;   // przesunięcie warstwy [jednostki]
    float3 hitPos;
    float tHit, grazing;

    float3 light = float3(0, 0, 0);
    float T = 1.0;   // ile tła jeszcze prześwituje przez chmury bliżej kamery

    // Cumulusy (i chmury burzowe): chmura ma grubość - trzy przekroje (spód, środek, wierzch) składane od najbliższego.
    // Nad głową wyglądają jak jeden kłąb, a z boku przekroje rozsuwają się i widać pionową budowę chmury.
    // Wierzch jest mniejszy (chmura zwęża się ku górze) i jaśniejszy (bliżej słońca), spód ciemniejszy.
    float2 toSun = normalize(sunDir.xz + 1e-4) * 0.10;
    float slot = floor(push.time * 4.0);
    float strike = step(1.0 - 0.05 * storm, hash21(float2(slot, 3.7)));
    float2 flashAt = (float2(hash21(float2(slot, 11.0)), hash21(float2(slot, 23.0))) - 0.5) * 3.0;
    float2 camUv = (push.cameraPosition.xz + wind) / max(push.cloudScale0, 1.0);
    bool aboveClouds = push.cameraPosition.y > push.cloudParams.z * 1.2;   // znad chmur składamy od wierzchu
    // Mniej przekrojów na niższej jakości: 2 - spód i wierzch, 1 - sam spód, także znad chmur: ma
    // pełny kształt chmury, a wierzch jest celowo mniejszy (sam wierzch gubiłby z góry większość chmur).
    const int slices = int(push.cloudDetail) + 1;
    const float sliceStep = slices > 2 ? 0.5 : 1.0;
    for (int k = 0; k < slices; ++k)
    {
        float frac01 = aboveClouds && slices > 1 ? 1.0 - k * sliceStep : k * sliceStep;   // 0 - spód, 1 - wierzch
        float layerH = push.cloudParams.z * (1.0 + 0.35 * frac01 * (1.0 + storm));   // burzowe są wyższe (kowadło)
        if (!cloudLayerHit(dir, layerH, curve, hitPos, tHit, grazing) || tHit > maxDist) continue;
        float2 uv = (hitPos.xz + wind) / max(push.cloudScale0, 1.0);
        float2 q = cumulusWarp(uv, push.time);
        float d = saturate(cumulusDensity(q, push.cloudCoverage, storm) - frac01 * (0.30 - 0.2 * storm));
        // Daleko szum chmur zmienia się szybciej niż piksele (migotałby) - gęstość przechodzi w średnią: przy horyzoncie
        // chmury zlewają się w gęsty pas, jak w prawdziwym świecie (perspektywa ściska wiele chmur w wąski pasek).
        float far = saturate(tHit / (push.cloudParams.z * 40.0));
        d = lerp(d, saturate(push.cloudCoverage * 0.9 + storm * 0.3) * (1.0 - frac01 * 0.3), far * far);
        if (d < 0.002) continue;
        // Cień własny: gęstość kawałek w stronę słońca. Zniekształcenie zmienia się wolno, więc bierzemy to z punktu
        // piksela (przesunięte o ten sam kawałek) - zamiast liczyć je drugi raz (8 oktaw szumu mniej na warstwę).
        float dSun = cumulusDensity(q + toSun, push.cloudCoverage, storm);
        float shadow = exp(-dSun * (2.2 + 3.0 * storm) * (1.0 - 0.4 * frac01));
        // Pod słońce brzegi (mała gęstość) świecą najmocniej - światło przechodzi przez cienką chmurę.
        float silver = phaseHG(cosSun, 0.75) * 3.0 * (1.0 - d);
        float3 sunPart = cloudSun * (shadow * (0.65 + 0.35 * saturate(sunDir.y * 3.0)) + silver) * (1.0 - 0.75 * storm);
        // Spód ciemny (zwłaszcza gruby i burzowy), wierzch jasny.
        float bottom = lerp(lerp(1.0, 0.45, d) * lerp(1.0, 0.35, storm * d), 1.0, frac01 * 0.6);
        float3 col = (sunPart * (0.75 + 0.35 * frac01) + skyAmbient * (0.75 + 0.25 * (1.0 - d))) * bottom;
        col = lerp(col, col * float3(0.82, 0.86, 0.95), storm);   // chłodny odcień burzy
        // Spód chmury burzowej nie jest jednolity: ciemniejsze i jaśniejsze płaty.
        if (storm > 0.0)   // bez burzy mnożnik i tak wynosi 1 - nie liczymy szumu
        {
            float mottle = smoothstep(0.3, 0.7, cloudFbm(uv * 1.7 + float2(push.time * 0.004, 2.3), 4));
            col *= lerp(1.0, 0.45 + 1.1 * mottle, storm * smoothstep(0.3, 0.9, d) * (1.0 - frac01));
        }
        // Błyskawica: w burzy czasem rozświetla chmury od środka (silniej grube miejsca).
        float flash = strike * storm * exp(-length(uv - camUv - flashAt) * 1.2) * (0.6 + 0.4 * sin(push.time * 60.0));
        col += float3(0.75, 0.8, 1.0) * flash * d * 2.0;
        // Dalekie chmury bledną w powietrzu (przy horyzoncie płynnie przechodzą w niebo), ale zostają widoczne.
        float haze = 1.0 - exp(-tHit / (push.cloudParams.z * 30.0));
        col = lerp(col, sky, haze * 0.7);
        float alpha = smoothstep(0.0, 0.3, d) * smoothstep(0.0, 0.03, grazing) * 0.85;
        light += T * alpha * saturate(col);
        T *= 1.0 - alpha;
    }

    // Cirrusy (za cumulusami): cienkie, jasne, przy zachodzie różowo-złote.
    if (push.cloudParams.y > 0.0 && cloudLayerHit(dir, push.cloudParams.z * 2.2, curve, hitPos, tHit, grazing) && tHit < maxDist)
    {
        float2 uv = (hitPos.xz + wind * 2.0) / max(push.cloudScale1 * 4.0, 1.0);
        float c = cirrusDensity(uv, push.time) * push.cloudParams.y * (1.0 - storm * 0.7);
        float3 col = highSun * (0.55 + 1.6 * phaseHG(cosSun, 0.5)) + skyAmbient;
        float haze = 1.0 - exp(-tHit / (push.cloudParams.z * 20.0));   // daleko toną w niebie
        float alpha = saturate(c * 0.7) * smoothstep(0.0, 0.03, grazing);
        light += T * alpha * lerp(col, sky, haze);
        T *= 1.0 - alpha;
    }
    return float4(light, 1.0 - T);
}

// Kierunek patrzenia przez punkt ekranu ndc (-1..1).
float3 cameraRay(float2 ndc)
{
    const float4 nearPoint = mul(invViewProj, float4(ndc, 0.0, 1.0));
    return normalize(nearPoint.xyz / nearPoint.w - push.cameraPosition.xyz);
}

// Jak mocno widać niebo nocne (0..1): jasne niebo zasłania gwiazdy, a przy horyzoncie gasi je gruba warstwa powietrza.
float nightVisibility(float3 sky, float3 viewDir)
{
    const float skyBright = saturate(dot(sky, float3(0.3, 0.5, 0.2)) * 9.0);
    return (1.0 - skyBright) * smoothstep(-0.02, 0.12, viewDir.y);
}

// Wielkość piksela jako zmiana kierunku patrzenia - od niej zależy wielkość gwiazd (pochodne: wołać poza if).
float starPixel(float3 viewDir)
{
    return length(fwidth(viewDir)) * 0.8;
}

// Niebo w kierunku rayDir: kolor bez tarczy słońca, a w alfie - jaka część światła tarczy dociera do kamery (zasłaniają ją
// planeta, chmury i zamglony horyzont). Dzięki temu tarczę można dołożyć osobno, w innej rozdzielczości.
//
// 1. Kolor nieba z rozpraszania w atmosferze (wspólne z atmosferą planet w 13_space).
// 2. Gwiazdy i droga mleczna prześwitują przez ciemne niebo (jasne niebo je zasłania - oko się do niego przyzwyczaja).
// 3. Chmury (cumulusy, cirrusy, burza) - te, które leżą w tle.
// 4. Przy horyzoncie przejście w kolor mgły sceny.
// withStars = false: bez gwiazd (sama droga mleczna) - niebo w połowie rozdzielczości, gwiazdy dokłada fragmentUpscale.
float4 skyWithoutSun(FragmentInput input, float3 rayDir, bool withStars)
{
    float3 sunDir = normalize(float3(push.sunDirX, push.sunDirY, push.sunDirZ));
    // Pod horyzontem (gdy teren czegoś nie zasłania) widać dalszy ciąg zamglonego horyzontu, lekko przygaszony -
    // jak daleka równina albo morze, a nie czarną dziurę.
    float belowHorizon = saturate(-rayDir.y * 6.0);
    float3 viewDir = normalize(float3(rayDir.x, max(rayDir.y, 0.002), rayDir.z));

    AtmosphereLayer air = skyAir();
    float tGround;
    float3 sky = skyColor(air, viewDir, sunDir, tGround);

    // Niebo nocne: gwiazdy widać tylko tam, gdzie niebo jest ciemne.
    const float nightVisible = nightVisibility(sky, viewDir);
    const float pixel = starPixel(viewDir);
    float3 night = float3(0.0, 0.0, 0.0);
    // W dzień mnożnik jest zerem - gwiazd i drogi mlecznej (szum 3D) nie liczymy.
    if (kNightSky && nightVisible > 0.0)
    {
        night = milkyWay(viewDir, push.skyMisc.x, push.skyMisc.z);
        if (withStars) night += starField(viewDir, pixel, push.skyMisc.x);
        night *= nightVisible;
    }

    // Chmury (prawdziwy kierunek - znad chmur widać je też pod horyzontem).
    float4 clouds = cloudLayers(rayDir, sunDir, input.cloudSun, input.highSun, sky, 1e12);
    float3 result = (sky + night) * (1.0 - clouds.a) + clouds.rgb;
    float sunVisible = tGround > 1e11 ? 1.0 - clouds.a : 0.0;   // tarcza pod horyzontem jest zasłonięta przez planetę

    float dim = lerp(1.0, 0.75, belowHorizon);
    result *= dim;
    sunVisible *= dim;

    if (fogEnabled != 0u)
    {
        // Przejście w kolor mgły sceny przy horyzoncie (teren w oddali i niebo stykają się bez szwu).
        // Wąski pas (ok. 5 stopni): szerszy zasłaniał chmury nad horyzontem, gdy kamera jest wysoko.
        float horizonThickness = 0.09;
        float skyFogFactor = saturate(1.0 - max(rayDir.y, 0.0) / horizonThickness);
        skyFogFactor = pow(skyFogFactor, 3.0);
        result = lerp(result, fogColor.rgb, skyFogFactor);
        sunVisible *= 1.0 - skyFogFactor;
    }
    return float4(result, sunVisible);
}

// Tarcza słońca w barwie światła po przejściu przez powietrze (przy horyzoncie czerwona i przygaszona).
float3 sunInDirection(FragmentInput input, float3 rayDir)
{
    const float3 sunDir = normalize(float3(push.sunDirX, push.sunDirY, push.sunDirZ));
    const float3 viewDir = normalize(float3(rayDir.x, max(rayDir.y, 0.002), rayDir.z));
    return sunDisc(viewDir, sunDir, push.sunRadius) * input.sunLight * 0.9;
}

/**
 * @brief Przebieg 1 - niebo (tło sceny, przed obiektami): skyWithoutSun + tarcza słońca, piksel po pikselu.
 * Chmury przed terenem (np. widziane znad nich) rysuje przebieg 2 - fragmentClouds.
 */
float4 fragmentMain(FragmentInput input) : SV_Target0
{
    float3 rayDir = cameraRay(input.ndc);
    // Przechwycenie do mapy otoczenia: kierunek z numeru ściany sześcianu zamiast z macierzy kamery.
    if (push.captureFace != 0u) rayDir = normalize(cubeFaceDirection(push.captureFace - 1u, input.ndc));
    const float4 sky = skyWithoutSun(input, rayDir, true);
    return float4(sky.rgb + sunInDirection(input, rayDir) * sky.a, 1.0);
}

/**
 * @brief Niebo na karcie bez VRS, krok 1: obraz w połowie rozdzielczości (SkydomeRenderer::beforeLighting).
 *
 * Kolor nieba i chmur zmienia się łagodnie, więc 4 razy mniej pikseli prawie nie zmienia obrazu. Liczymy tylko tam, gdzie
 * niebo będzie widać: krok 2 czyta ten obraz dwuliniowo, więc piksel małego obrazu wpływa na 4 x 4 piksele ekranu -
 * jeśli wszystkie zajmuje geometria, jest zbędny. push.cloudParams.w = głębokość z G-Buffera (0 - tło).
 */
float4 fragmentHalf(FragmentInput input) : SV_Target0
{
    Texture2D sceneDepth = textures[(uint)push.cloudParams.w];
    uint w, h;
    sceneDepth.GetDimensions(w, h);
    const float2 size = float2(w, h);
    // Styk czterech pikseli ekranu, które pokrywa ten piksel; każdy Gather bierze 2 x 2 piksele wokół podanego punktu.
    const float2 center = floor(input.position.xy) * 2.0 + 1.0;
    // Punkty blisko brzegu ekranu przycięte - wspólny sampler powtarza obraz z drugiej strony.
    const float2 lo = max(center - 1.0, 1.0) / size;
    const float2 hi = min(center + 1.0, size - 1.0) / size;
    const float4 covered = min(min(sceneDepth.GatherRed(globalSampler, lo), sceneDepth.GatherRed(globalSampler, hi)),
                               min(sceneDepth.GatherRed(globalSampler, float2(lo.x, hi.y)),
                                   sceneDepth.GatherRed(globalSampler, float2(hi.x, lo.y))));
    if (min(min(covered.x, covered.y), min(covered.z, covered.w)) > 0.0)
        return float4(0.0, 0.0, 0.0, 0.0);
    // Środek bloku 2 x 2 piksele ekranu (przy nieparzystym rozmiarze mały obraz wystaje za brzeg).
    return skyWithoutSun(input, cameraRay(center / size * 2.0 - 1.0), false);
}

/**
 * @brief Krok 2: mały obraz nieba rozciągnięty na ekran; tarcza słońca i gwiazdy liczone tutaj, więc są ostre. Alfa małego obrazu
 * mówi, ile ich światła przepuszczają chmury i mgła.
 * push.cloudParams.w = obraz z kroku 1.
 */
float4 fragmentUpscale(FragmentInput input) : SV_Target0
{
    Texture2D halfSky = textures[(uint)push.cloudParams.w];
    uint w, h;
    halfSky.GetDimensions(w, h);
    const float2 size = float2(w, h);
    const float2 uv = clamp(input.position.xy * 0.5, 0.5, size - 0.5) / size;   // bez zawijania na brzegach
    const float4 sky = halfSky.SampleLevel(globalSampler, uv, 0.0);
    const float3 rayDir = cameraRay(input.ndc);
    float3 points = sunInDirection(input, rayDir);
    if (kNightSky)
    {
        const float3 viewDir = normalize(float3(rayDir.x, max(rayDir.y, 0.002), rayDir.z));
        const float pixel = starPixel(viewDir);
        float tGround;
        const float3 sunDir = normalize(float3(push.sunDirX, push.sunDirY, push.sunDirZ));
        const float visible = nightVisibility(skyColor(skyAir(), viewDir, sunDir, tGround), viewDir);
        if (visible > 0.0) points += starField(viewDir, pixel, push.skyMisc.x) * visible;
    }
    return float4(sky.rgb + points * sky.a, 1.0);
}

/**
 * @brief Przebieg 2 - chmury przed obiektami (po scenie, mieszanie premultiplied: obraz * (1 - a) + rgb).
 *
 * Niebo jest tłem, więc teren zasłoniłby chmury leżące między nim a kamerą: widziane z góry, albo przed szczytem
 * wysokiej góry. Ten przebieg czyta głębokość sceny i dorysowuje tylko chmury bliższe niż obiekt w danym pikselu.
 * Piksele nieba (głębokość 1) pomija - tam chmury narysował już przebieg 1. push.cloudParams.w = indeks tekstury głębokości.
 */
float4 fragmentClouds(FragmentInput input) : SV_Target0
{
    float depth = textures[(uint)push.cloudParams.w].Load(int3(int2(input.position.xy), 0)).r;
    if (depth >= 1.0) discard;
    float4 nearPoint = mul(invViewProj, float4(input.ndc, 0.0, 1.0));
    float3 rayDir = normalize(nearPoint.xyz / nearPoint.w - push.cameraPosition.xyz);
    float4 world = mul(invViewProj, float4(input.ndc, depth, 1.0));
    float sceneDist = distance(world.xyz / world.w, push.cameraPosition.xyz);
    // Szybkie odrzucenie: najbliższa możliwa chmura i tak jest za obiektem (zwykły widok z ziemi na teren).
    if (nearestCloudDistance(rayDir) > sceneDist) discard;

    float3 sunDir = normalize(float3(push.sunDirX, push.sunDirY, push.sunDirZ));
    AtmosphereLayer air = skyAir();
    float tGround;
    float3 sky = skyColor(air, normalize(float3(rayDir.x, max(rayDir.y, 0.002), rayDir.z)), sunDir, tGround);
    float4 clouds = cloudLayers(rayDir, sunDir, input.cloudSun, input.highSun, sky, sceneDist);
    if (clouds.a < 0.002) discard;
    return clouds;
}

// Tablica barw atmosfery (256 x 128), którą wypełnia mainSkyLut.
[[vk::binding(0, 1)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> skyLutTarget;

/**
 * @brief Compute: wypełnia tablicę nieba (jeden wątek = jeden teksel), raz na klatkę przed rysowaniem
 * (SkydomeRenderer::preRender). Te same push constants co niebo - ta sama kamera, słońce i powietrze.
 */
[numthreads(8, 8, 1)]
void mainSkyLut(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= (uint)kSkyLutWidth || id.y >= (uint)kSkyLutHeight) return;
    float3 sunDir = normalize(float3(push.sunDirX, push.sunDirY, push.sunDirZ));
    skyLutTarget[id.xy] = float4(skyColorDirect(skyAir(), skyLutDirection(id.xy, sunDir), sunDir), 1.0);
}
