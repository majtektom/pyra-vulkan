// =====================================================================================
// Odczyt tekstur materiału zwykłych siatek - wspólny dla G-Buffera (gbuffer_common.slang) i shadera forward
// (default.slang). Parametry z rekordu materiału (shared/material/material_data.slang przez shared/object/object_push.slang):
//   materialUvTransform / materialUvScroll - skala, przesunięcie i przesuwanie UV w czasie,
//   materialOptics().w - mapowanie trójplanarne (tekstura rzutowana z trzech osi świata zamiast UV siatki),
//   materialEmissiveFactor / materialEmissiveTextureFactor - stałe świecenie i barwa mapy emisji.
// =====================================================================================

import shared.frame.globals;
import shared.object.object_push;
import shared.material.surface;
import shared.material.material_data;
import shared.frame.bindless;

// UV siatki po transformacji materiału (vertex shader): UV * skala + przesunięcie + przesuwanie w czasie.
// frac: przesunięcie zostaje w zakresie 0..1 (tekstura i tak się powtarza), więc po godzinach gry UV nie tracą precyzji.
float2 materialUv(float2 uv)
{
    const float4 t = materialUvTransform();
    return uv * t.xy + t.zw + frac(materialUvScroll() * timeSeconds);
}

// Wagi trzech rzutów mapowania trójplanarnego: oś, wzdłuż której patrzy normalna, dostaje najwięcej.
// Potęga 4 zawęża strefę mieszania - na krawędzi między rzutami tekstury mniej się "rozmazują".
float3 triplanarWeights(float3 N)
{
    float3 w = pow(abs(N), 4.0);
    return w / max(w.x + w.y + w.z, 1e-5);
}

// Tekstura materiału: zwykłe UV albo (materialOptics().w > 0) mapowanie trójplanarne z położenia w świecie -
// trzy odczyty (rzut na płaszczyzny YZ, XZ i XY) zmieszane wagami normalnej. Nie potrzebuje UV, więc tekstura
// ma tę samą wielkość na całej bryle (bez rozciągnięć przy biegunach kuli i szwów).
float4 sampleMaterialTexture(uint textureSet, float2 uv, float3 worldPos, float3 N)
{
    const float scale = materialOptics().w;
    if (scale <= 0.0 || textureSet < kSolidTextureCount)
        return sampleOrSolid(textureSet, uv);
    const float3 p = worldPos / scale;
    const float3 w = triplanarWeights(N);
    return textures[textureSet].Sample(globalSampler, p.zy) * w.x +
           textures[textureSet].Sample(globalSampler, p.xz) * w.y +
           textures[textureSet].Sample(globalSampler, p.xy) * w.z;
}

// =====================================================================================
// PARALAKSA (parallax occlusion mapping). Mapa wysokości opisuje relief: jasne = wierzch, ciemne = dno wgłębienia
// głębokości parallaxDepth (Material::parallaxDepth, jednostki świata). Patrząc ukośnie na prawdziwy relief, w danym pikselu
// widzimy nie punkt pod nim, tylko punkt, w który promień wzroku trafi dopiero w głębi (albo wierzch wcześniejszego
// wzniesienia). Liczymy to krokami: idziemy promieniem w głąb warstwami, przesuwając UV, aż promień zejdzie poniżej
// reliefu; ostatni odcinek dzielimy liniowo. Wszystkie tekstury materiału czytamy potem w tym nowym UV - cegły
// wystają z zaprawy, kamienie z fug, choć siatka jest płaska (obrys bryły się nie zmienia).
// =====================================================================================

// Czy materiał ma paralaksę: głębokość > 0 (bez mapy renderer zeruje głębokość) i zwykłe UV (trójplanarne nie ma
// jednego UV do przesuwania).
bool parallaxEnabled()
{
    return material().parallaxDepth > 0.0 && materialOptics().w <= 0.0;
}

// Głębokość reliefu w uv: 0 - wierzch (biel mapy), 1 - dno. SampleGrad z pochodnymi oryginalnego UV: w pętli zwykłe
// Sample liczyłoby poziom mip z UV przesuniętych różnie w sąsiednich pikselach (migotanie na krawędziach warstw).
float parallaxDepthAt(float2 uv, float2 gx, float2 gy)
{
    return 1.0 - textures[material().heightTextureSet].SampleGrad(globalSampler, uv, gx, gy).r;
}

// UV po paralaksie dla piksela w worldPos z normalną N (strona widziana przez kamerę). Bez paralaksy - uv bez zmian.
float2 parallaxUv(float2 uv, float3 worldPos, float3 N)
{
    if (!parallaxEnabled())
        return uv;
    // Jak zmienia się UV, gdy idziemy po powierzchni w świecie: gradienty u i v (z pochodnych ekranowych - siatki nie
    // mają tangentów; ten sam pomysł co perturbNormal). Dla przesunięcia d w płaszczyźnie: du = dot(gradU, d).
    // Pochodne liczymy PRZED rozgałęzieniami zależnymi od piksela - ddx/ddy wymagają, żeby sąsiednie piksele
    // (czwórka 2x2) wykonywały ten sam kod.
    const float3 dp1 = ddx(worldPos);
    const float3 dp2 = ddy(worldPos);
    const float2 gx = ddx(uv);
    const float2 gy = ddy(uv);
    const float3 V = normalize(cameraPos.xyz - worldPos);
    const float NdotV = dot(N, V);
    if (NdotV <= 0.01)
        return uv;
    const float3 dp2perp = cross(dp2, N);
    const float3 dp1perp = cross(N, dp1);
    const float det = dot(dp1, dp2perp);
    if (abs(det) < 1e-14)
        return uv;
    const float3 gradU = (dp2perp * gx.x + dp1perp * gy.x) / det;
    const float3 gradV = (dp2perp * gx.y + dp1perp * gy.y) / det;
    // Promień wchodzi pod powierzchnię wzdłuż -V: na głębokości h przesuwa się w bok o -V * h / NdotV (część
    // styczna). Przy bardzo ukośnym patrzeniu przesunięcie rośnie bez granic - ograniczamy dzielnik.
    const float2 fullOffset = -float2(dot(gradU, V), dot(gradV, V)) * material().parallaxDepth / max(NdotV, 0.2);
    // Więcej kroków przy patrzeniu z ukosa (dłuższa droga promienia w reliefie), mniej na wprost.
    const float steps = lerp(32.0, 8.0, NdotV);
    const float layer = 1.0 / steps;
    const float2 deltaUv = fullOffset * layer;
    float2 cur = uv;
    float rayDepth = 0.0;
    float mapDepth = parallaxDepthAt(cur, gx, gy);
    [loop] for (int i = 0; i < 32 && rayDepth < mapDepth; ++i)
    {
        cur += deltaUv;
        rayDepth += layer;
        mapDepth = parallaxDepthAt(cur, gx, gy);
    }
    // Ostatni odcinek: punkt przecięcia promienia z reliefem między poprzednią a obecną warstwą (interpolacja liniowa).
    const float2 prev = cur - deltaUv;
    const float after = mapDepth - rayDepth;                                   // <= 0: promień już pod reliefem
    const float before = parallaxDepthAt(prev, gx, gy) - (rayDepth - layer);   // > 0: jeszcze nad reliefem
    const float w = after / min(after - before, -1e-5);
    return lerp(cur, prev, saturate(w));
}

// Normalna powierzchni z mapy normalnych. Zwykłe UV: perturbNormal (układ styczny z pochodnych ekranowych).
// Trójplanarnie: każdy rzut ma własny układ styczny = osie świata; mieszanie "whiteout" (dodanie nachylenia
// z mapy do nachylenia normalnej w płaszczyźnie rzutu) daje gładkie przejścia między rzutami.
// sampleUv - UV odczytu mapy (po paralaksie), uv - UV siatki do układu stycznego (pochodne ekranowe bez skoków).
float3 materialNormal(float3 N, float3 worldPos, float2 uv, float2 sampleUv)
{
    const uint normalTextureSet = material().normalTextureSet;
    const float bumpIntensity = material().bumpIntensity;
    const float scale = materialOptics().w;
    if (scale <= 0.0)
        return perturbNormal(N, worldPos, uv, sampleOrSolid(normalTextureSet, sampleUv).xyz, bumpIntensity);
    if (bumpIntensity <= 0.001 || normalTextureSet == kSolidFlatNormal)   // bez mapy normalna zostaje - bez trzech odczytów
        return N;
    const float3 p = worldPos / scale;
    const float3 w = triplanarWeights(N);
    float3 tx = textures[normalTextureSet].Sample(globalSampler, p.zy).xyz * 2.0 - 1.0;
    float3 ty = textures[normalTextureSet].Sample(globalSampler, p.xz).xyz * 2.0 - 1.0;
    float3 tz = textures[normalTextureSet].Sample(globalSampler, p.xy).xyz * 2.0 - 1.0;
    tx.xy *= bumpIntensity;
    ty.xy *= bumpIntensity;
    tz.xy *= bumpIntensity;
    // Rzut X: osie tekstury (u, v) = (z, y) świata, rzut Y: (x, z), rzut Z: (x, y). abs(..) * sign(N) zachowuje
    // stronę bryły (rzut działa tak samo z przodu i z tyłu).
    tx = float3(tx.xy + N.zy, abs(tx.z) * N.x);
    ty = float3(ty.xy + N.xz, abs(ty.z) * N.y);
    tz = float3(tz.xy + N.xy, abs(tz.z) * N.z);
    return normalize(tx.zyx * w.x + ty.xzy * w.y + tz.xyz * w.z);
}

// Wersja bez paralaksy (odczyt i układ styczny z tego samego UV).
float3 materialNormal(float3 N, float3 worldPos, float2 uv)
{
    return materialNormal(N, worldPos, uv, uv);
}

// Świecenie: mapa emisji razy jej barwa i siła (Material::emissionTextureColor * emissionStrength) plus stały kolor
// świecenia (Material::emissionColor * emissionStrength).
float3 materialEmission(float3 emissiveTexture)
{
    return emissiveTexture * materialEmissiveTextureFactor() + materialEmissiveFactor();
}

// Warstwy materiału z rekordu materiału do opisu powierzchni: lakier (clearcoat), meszek, rozpraszanie podpowierzchniowe
// i opalizacja. Jedno miejsce dla wszystkich shaderów materiałów (default, G-Buffer, roślinność, teren) - nowy
// parametr materiału dopisany tutaj działa wszędzie. G-Buffer zapisuje z nich tylko lakier (reszta = ścieżka forward).
void applyMaterialLayers(inout SurfaceData s)
{
    s.clearcoat = material().clearcoat;
    s.clearcoatRoughness = material().clearcoatRoughness;
    const float4 sheen = materialSheen();
    s.sheenColor = sheen.rgb;
    s.sheenRoughness = sheen.a;
    s.subsurface = materialSubsurface();
    s.iridescence = materialIridescence().x;
    s.iridescenceThickness = materialIridescence().y;
}

// Anizotropia materiału (metal szczotkowany): siła z rekordu materiału i kierunek odblasku w świecie - oś u tekstury
// (jak w perturbNormal: z pochodnych ekranowych pozycji i UV, bez tangentów w wierzchołkach), rzutowana na
// płaszczyznę styczną i obrócona wokół normalnej o materialAnisotropy().y. uv - UV siatki (gładkie pochodne).
// Woła ją shader forward po ustawieniu s.normal i s.worldPos.
void applyMaterialAnisotropy(inout SurfaceData s, float2 uv)
{
    // Pochodne przed rozgałęzieniem - ddx/ddy wymagają, żeby cała czwórka pikseli 2x2 wykonywała ten sam kod.
    const float3 dp1 = ddx(s.worldPos);
    const float3 dp2 = ddy(s.worldPos);
    const float2 duv1 = ddx(uv);
    const float2 duv2 = ddy(uv);
    const float2 params = materialAnisotropy();
    if (params.x <= 0.0)
        return;
    const float3 N = s.normal;
    // Kierunek wzrostu u w świecie (rozwiązanie układu dp = T * du + B * dv dla dwóch sąsiednich pikseli).
    const float3 tRaw = dp1 * duv2.y - dp2 * duv1.y;
    const float3 tProj = tRaw - N * dot(N, tRaw);
    if (dot(tProj, tProj) <= 1e-12)
        return;
    // Znak wyznacznika UV: przy odbitym lustrzanie UV kierunek u liczony wprost byłby odwrócony.
    const float3 T = normalize(tProj) * (duv1.x * duv2.y - duv1.y * duv2.x < 0.0 ? -1.0 : 1.0);
    const float3 B = cross(N, T);
    float sn, cs;
    sincos(params.y, sn, cs);
    s.anisotropy = saturate(params.x);
    s.anisotropyDirection = normalize(T * cs + B * sn);
}
