import shared.math.cube_map;   // kierunek piksela ściany sześcianu
import shared.math.sh9;        // harmoniki sferyczne (mainSh)

// =====================================================================================
// Filtrowanie mapy otoczenia do odbić (IBL - image based lighting), wołane z renderer_ibl.cpp.
//
// Gładka powierzchnia (lustro, chrom) odbija otoczenie dokładnie w jednym kierunku. Chropowata ma mikroskopijne
// nierówności i odbija naraz cały stożek kierunków - widać rozmyte otoczenie. Tego rozmycia nie da się liczyć dla
// każdego piksela ekranu (setki próbek), więc robimy je raz, z góry: każdy poziom mip mapy docelowej to otoczenie
// rozmyte dla innej chropowatości (poziom 0 - lustro, ostatni - chropowatość 1). Shader oświetlenia czyta potem
// jedną próbkę z poziomu = chropowatość * liczba poziomów (environmentSpecular w surface_lighting.slang).
// Drugi punkt wejścia, mainSh, streszcza to samo niebo do 9 współczynników harmonik sferycznych - z nich liczone
// jest światło otoczenia matowych powierzchni (shared/math/sh9.slang).
//
// Rozmycie to średnia z kierunków losowanych wg rozkładu nierówności GGX (tego samego, którego używa światło
// bezpośrednie w surface_lighting.slang) - "importance sampling": próbki gęściej tam, gdzie odbicie jest silne.
// =====================================================================================

struct IblPrefilterPush
{
    float roughness;      // chropowatość tego poziomu mip (0 - zwykła kopia)
    uint faceSize;        // rozmiar ściany poziomu docelowego [piksele]
    float sourceSize;     // rozmiar ściany źródła na poziomie 0 [piksele]
    uint sampleCount;     // liczba próbek na piksel
    float4 groundColor;   // rgb - jasność ziemi widzianej w odbiciu (dolna półkula); w - wolne
};
[[vk::push_constant]] ConstantBuffer<IblPrefilterPush> push;

// Niebo przechwycone w tej klatce (6 ścian z mipmapami) i jeden poziom mapy docelowej do zapisu.
[[vk::binding(0, 0)]] TextureCube<float4> sourceCube;
[[vk::binding(0, 0)]] SamplerState sourceSampler;
// Format zapisu musi zgadzać się z obrazem (R16G16B16A16_SFLOAT - jak scena HDR); bez atrybutu kompilator deklaruje
// Rgba32f, a zapis do obrazu innego formatu daje w Vulkanie niezdefiniowane wartości (atrybut rozumie slangc).
[[vk::binding(1, 0)]] [[vk::image_format("rgba16f")]] RWTexture2DArray<float4> target;

static const float kPi = 3.14159265;

// Światło przychodzące z kierunku dir: niebo, a poniżej horyzontu ziemia. Niebo przechwytujemy bez terenu, więc
// pod horyzontem byłaby jego zamglona kontynuacja - auto stojące na ziemi odbijałoby jasną mgłę zamiast gruntu.
float3 sourceRadiance(float3 dir, float lod)
{
    const float3 sky = sourceCube.SampleLevel(sourceSampler, dir, lod).rgb;
    const float ground = smoothstep(0.0, 0.12, -dir.y / max(length(dir), 1e-4));
    return lerp(sky, push.groundColor.rgb, ground);
}

// Ciąg Hammersleya: równomiernie rozłożone punkty w kwadracie [0,1)^2 (lepsze od losowych - mniej szumu).
float2 hammersley(uint i, uint n)
{
    return float2(float(i) / float(n), float(reversebits(i)) * 2.3283064365386963e-10);
}

// Wektor połówkowy H wylosowany wg rozkładu GGX wokół normalnej N (a = chropowatość^2).
float3 importanceSampleGgx(float2 xi, float3 N, float a)
{
    const float phi = 2.0 * kPi * xi.x;
    const float cosTheta = sqrt((1.0 - xi.y) / (1.0 + (a * a - 1.0) * xi.y));
    const float sinTheta = sqrt(1.0 - cosTheta * cosTheta);
    const float3 h = float3(cos(phi) * sinTheta, sin(phi) * sinTheta, cosTheta);
    const float3 up = abs(N.y) < 0.999 ? float3(0.0, 1.0, 0.0) : float3(1.0, 0.0, 0.0);
    const float3 tangentX = normalize(cross(up, N));
    const float3 tangentY = cross(N, tangentX);
    return normalize(tangentX * h.x + tangentY * h.y + N * h.z);
}

// Rozkład nierówności GGX (ile mikropowierzchni ma normalną H) - do wyboru poziomu mip źródła.
float distributionGgx(float NdotH, float a)
{
    const float a2 = a * a;
    const float d = NdotH * NdotH * (a2 - 1.0) + 1.0;
    return a2 / (kPi * d * d);
}

// Jeden piksel jednej ściany poziomu docelowego (id.z = numer ściany). Przyjmujemy, że patrzymy prosto na powierzchnię
// (V = N = R) - standardowe uproszczenie "split sum"; zależność od kąta dokłada shader oświetlenia (envBrdfApprox).
[numthreads(8, 8, 1)]
void mainPrefilter(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= push.faceSize || id.y >= push.faceSize) return;
    const float2 st = (float2(id.xy) + 0.5) / float(push.faceSize) * 2.0 - 1.0;
    const float3 N = normalize(cubeFaceDirection(id.z, st));
    if (push.roughness <= 0.0)
    {
        target[id] = float4(sourceRadiance(N, 0.0), 1.0);
        return;
    }
    const float a = push.roughness * push.roughness;
    // Kąt bryłowy jednego piksela źródła - próbka "pokrywająca" większy kąt czyta mniejszy (rozmyty) poziom mip
    // źródła, inaczej 64 próbki dałyby ziarniste, migoczące odbicie.
    const float texelSolidAngle = 4.0 * kPi / (6.0 * push.sourceSize * push.sourceSize);
    float3 sum = float3(0.0, 0.0, 0.0);
    float weight = 0.0;
    for (uint i = 0u; i < push.sampleCount; ++i)
    {
        const float3 H = importanceSampleGgx(hammersley(i, push.sampleCount), N, a);
        const float3 L = 2.0 * dot(N, H) * H - N;
        const float NdotL = dot(N, L);
        if (NdotL <= 0.0) continue;
        const float NdotH = saturate(dot(N, H));
        const float pdf = distributionGgx(NdotH, a) * 0.25 + 1e-4;   // V = N, więc VdotH = NdotH i skraca się
        const float sampleSolidAngle = 1.0 / (float(push.sampleCount) * pdf);
        const float lod = max(0.5 * log2(sampleSolidAngle / texelSolidAngle) + 1.0, 0.0);
        sum += sourceRadiance(L, lod) * NdotL;
        weight += NdotL;
    }
    target[id] = float4(sum / max(weight, 1e-4), 1.0);
}

// ---------------------------------------------------------------------------------------------------------------
// Światło otoczenia z nieba w harmonikach sferycznych. Jedna grupa 64 wątków przechodzi wszystkie piksele ścian
// przechwycenia na poziomie mip ze ścianą 16 x 16 (1536 kierunków - do światła rozproszonego aż nadto) i sumuje
// jasność * funkcję bazową * kąt bryłowy piksela. Wynik: 9 pikseli warstwy 0 obrazu target (piksel i = współczynnik
// i, już po splocie z cos / pi i podzielony przez jasność dla normalnej w górę - shEvaluate9 w surface_lighting.slang
// daje od razu względne światło zebrane przez powierzchnię).
// ---------------------------------------------------------------------------------------------------------------

static const uint kShThreads = 64u;
static const uint kShFaceSize = 16u;   // ściana na czytanym poziomie mip źródła
groupshared float3 shPartial[kShThreads * 9u];
groupshared float shWeight[kShThreads];
groupshared float3 shCoefficients[9];

// Jedna grupa 64 wątków: każdy sumuje swoją część pikseli sześcianu, potem redukcja w pamięci grupy (opis wyżej).
[numthreads(64, 1, 1)]
void mainSh(uint3 tid : SV_GroupThreadID)
{
    const uint thread = tid.x;
    const float lod = log2(max(push.sourceSize / float(kShFaceSize), 1.0));
    float3 sum[9];
    for (uint k = 0u; k < 9u; ++k) sum[k] = float3(0.0, 0.0, 0.0);
    float weight = 0.0;
    const uint texels = 6u * kShFaceSize * kShFaceSize;
    for (uint t = thread; t < texels; t += kShThreads)
    {
        const uint face = t / (kShFaceSize * kShFaceSize);
        const uint inFace = t % (kShFaceSize * kShFaceSize);
        const float2 st = (float2(inFace % kShFaceSize, inFace / kShFaceSize) + 0.5) / float(kShFaceSize) * 2.0 - 1.0;
        const float3 dir = normalize(cubeFaceDirection(face, st));
        // Kąt bryłowy piksela: piksele przy rogach ściany widać pod mniejszym kątem (są dalej i ukośnie).
        const float solidAngle = 4.0 / (float(kShFaceSize * kShFaceSize) * pow(1.0 + dot(st, st), 1.5));
        const float3 radiance = sourceRadiance(dir, lod) * solidAngle;
        float b[9];
        shBasis9(dir, b);
        for (uint k = 0u; k < 9u; ++k) sum[k] += radiance * b[k];
        weight += solidAngle;
    }
    for (uint k = 0u; k < 9u; ++k) shPartial[thread * 9u + k] = sum[k];
    shWeight[thread] = weight;
    GroupMemoryBarrierWithGroupSync();
    // Sumowanie drzewem: w każdym kroku połowa wątków dodaje wynik drugiej połowy.
    for (uint stride = kShThreads / 2u; stride > 0u; stride /= 2u)
    {
        if (thread < stride)
        {
            for (uint k = 0u; k < 9u; ++k) shPartial[thread * 9u + k] += shPartial[(thread + stride) * 9u + k];
            shWeight[thread] += shWeight[thread + stride];
        }
        GroupMemoryBarrierWithGroupSync();
    }
    if (thread < 9u)
    {
        // Suma kątów bryłowych powinna dać 4 pi - poprawka usuwa drobny błąd przybliżonego wzoru na kąt piksela.
        const float normalize4Pi = 4.0 * kPi / max(shWeight[0], 1e-4);
        shCoefficients[thread] = shPartial[thread] * normalize4Pi * shCosineBand(thread);
    }
    GroupMemoryBarrierWithGroupSync();
    if (thread < 9u)
    {
        // Normalizacja do "powierzchnia patrząca w górę = 1 (jasność)": ambientLight mnoży wynik przez dawną jasność
        // otoczenia gry (ambientColor * ambientStrength), więc zmienia się tylko rozkład barw i kierunków. Liczona tu,
        // raz na przechwycenie nieba - wcześniej każdy piksel liczył ją sam (9 dodatkowych odczytów tekstury).
        float b[9];
        shBasis9(float3(0.0, 1.0, 0.0), b);
        float3 up = float3(0.0, 0.0, 0.0);
        for (uint k = 0u; k < 9u; ++k) up += shCoefficients[k] * b[k];
        const float skyUp = dot(max(up, 0.0), float3(0.2126, 0.7152, 0.0722));
        target[uint3(thread, 0u, 0u)] = float4(shCoefficients[thread] / max(skyUp, 1e-5), 1.0);
    }
}
