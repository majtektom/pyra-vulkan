// =====================================================================================
// PRZEMIESZCZENIE Z TESELACJĄ (Material::displacementHeight). Wspólne dla obrazu (displacement/displacement.slang)
// i map cieni (displacement_shadow/displacement_shadow.slang) - cień powstaje z dokładnie tej samej geometrii.
//
// Etapy: shader wierzchołków przekazuje punkty w świecie -> shader kadłuba (hull) mówi, na ile kawałków podzielić
// każdą krawędź (displacementEdgeTess) -> sprzętowy teselator tworzy nowe wierzchołki -> shader domeny (domain)
// liczy ich położenie z wag barycentrycznych i przesuwa wzdłuż normalnej o wysokość z mapy (displacePoint).
// Korzysta z shared/frame/globals.slang (kamera, rzutowanie, tablica tekstur) - import niżej.
// =====================================================================================

import shared.frame.globals;
import shared.frame.bindless;

// Na ile kawałków podzielić krawędź a-b (punkty w świecie): tak, żeby kawałek miał na ekranie ok. edgePixels pikseli.
// Zależy TYLKO od samej krawędzi (długość, odległość jej środka od kamery) - dwa trójkąty ze wspólną krawędzią dzielą
// ją identycznie, więc między nimi nie ma szczelin (ta sama zasada co terrainEdgeTess). Kamera jest ta sama dla
// obrazu i cieni, więc mapa cieni dostaje ten sam podział co ekran.
float displacementEdgeTess(float3 a, float3 b, float edgePixels, float maxFactor)
{
    const float dist = max(length((a + b) * 0.5 - cameraPos.xyz), 1e-3);
    // Długość na ekranie: rzut perspektywiczny skaluje ją przez proj[1][1] / odległość (w połówkach wysokości
    // ekranu); screenTexelY = 1 / wysokość obrazu w pikselach.
    const float pixels = length(b - a) * abs(proj[1][1]) * 0.5 / (dist * max(screenTexelY, 1e-6));
    return clamp(pixels / max(edgePixels, 1.0), 1.0, max(maxFactor, 1.0));
}

// Teselacja Phonga (Boubekeur, Alexa 2008): punkt z wag barycentrycznych leży na PŁASKIM trójkącie - rzadka siatka
// bazowa (np. kula z 32 segmentami) miałaby po podziale kanciasty obrys. Rzutujemy go na płaszczyzny styczne
// w trzech wierzchołkach (wyznaczone ich normalnymi) i mieszamy te rzuty tymi samymi wagami - wychodzi gładka,
// zaokrąglona powierzchnia. shape = 0.75 (wartość z pracy): 0 - płaski trójkąt, 1 - pełne zaokrąglenie.
// Na krawędzi liczą się tylko jej dwa wierzchołki, więc sąsiednie trójkąty dają ten sam punkt (bez szczelin);
// płaskie ściany (wszystkie normalne równe) zostają płaskie.
float3 phongTessellation(float3 bary, float3 p0, float3 p1, float3 p2, float3 n0, float3 n1, float3 n2)
{
    const float shape = 0.75;
    const float3 p = p0 * bary.x + p1 * bary.y + p2 * bary.z;
    const float3 q0 = p - dot(p - p0, n0) * n0;
    const float3 q1 = p - dot(p - p1, n1) * n1;
    const float3 q2 = p - dot(p - p2, n2) * n2;
    return lerp(p, q0 * bary.x + q1 * bary.y + q2 * bary.z, shape);
}

// Czy trójkąt na pewno leży poza kadrem viewProj (kamery albo światła) - także po przesunięciu reliefu: sprawdzamy
// 6 punktów (każdy wierzchołek przesunięty do najniższej i najwyższej wysokości z mapy). Taki trójkąt dostaje podział 0
// i teselator go pomija - nie liczymy domain shadera dla części obiektu, której nie widać (np. połowa kuli poza kaskadą
// cieni). Punkt za "okiem" (w <= 0) - nie oceniamy, zostaje.
bool displacementPatchOutside(float4x4 viewProj, float3 p0, float3 p1, float3 p2, float3 n0, float3 n1, float3 n2,
                              float height, float midLevel)
{
    const float lo = -midLevel * height;
    const float hi = (1.0 - midLevel) * height;
    const float3 pts[6] = { p0 + n0 * lo, p0 + n0 * hi, p1 + n1 * lo, p1 + n1 * hi, p2 + n2 * lo, p2 + n2 * hi };
    int left = 0, right = 0, bottom = 0, top = 0;
    [unroll] for (int i = 0; i < 6; ++i)
    {
        const float4 c = mul(viewProj, float4(pts[i], 1.0));
        if (c.w <= 0.0)
            return false;
        left += c.x < -c.w ? 1 : 0;
        right += c.x > c.w ? 1 : 0;
        bottom += c.y < -c.w ? 1 : 0;
        top += c.y > c.w ? 1 : 0;
    }
    return left == 6 || right == 6 || bottom == 6 || top == 6;
}

// Poziom mip mapy wysokości dla wierzchołka po podziale: im rzadsze wierzchołki względem tekseli, tym bardziej
// rozmyta mapa (inaczej odległy relief "migocze" - każdy wierzchołek trafia w inny pojedynczy teksel).
// Wierzchołki na krawędzi biorą poziom z tej krawędzi (sąsiedni trójkąt policzy dla nich to samo - bez szczelin),
// narożniki - poziom 0 (wspólne dla wszystkich trójkątów wokół), wnętrze - z podziału wnętrza.
float displacementLod(uint heightTex, float3 bary, float2 uv0, float2 uv1, float2 uv2, float4 factors)
{
    uint w, h;
    textures[heightTex].GetDimensions(w, h);
    const float texels = float(max(w, h));
    const bool e0 = bary.x == 0.0, e1 = bary.y == 0.0, e2 = bary.z == 0.0;
    if (int(e0) + int(e1) + int(e2) >= 2)
        return 0.0;   // narożnik trójkąta
    float span, factor;
    if (e0)      { span = length(uv2 - uv1); factor = factors.x; }   // krawędź naprzeciw wierzchołka 0
    else if (e1) { span = length(uv0 - uv2); factor = factors.y; }
    else if (e2) { span = length(uv1 - uv0); factor = factors.z; }
    else         { span = max(length(uv1 - uv0), max(length(uv2 - uv1), length(uv0 - uv2))); factor = factors.w; }
    return log2(max(span * texels / max(factor, 1.0), 1.0));
}

// Punkt powierzchni przesunięty wzdłuż normalnej: (wysokość z mapy - midLevel) * height. Mapa: kanał R, biel = wierzch.
float3 displacePoint(float3 worldPos, float3 worldNormal, uint heightTex, float2 uv, float lod, float height, float midLevel)
{
    const float h = textures[heightTex].SampleLevel(globalSampler, uv, lod).r;
    return worldPos + worldNormal * ((h - midLevel) * height);
}

// Wierzchołek po podziale z reliefem albo bez: height = 0 to samo wygładzanie teselacją Phonga
// (Material::tessellationSmoothing, np. kanciaste modele MD2) - wtedy materiał nie ma mapy wysokości i NIE wolno
// jej czytać (indeks tekstury jest pusty). Odczyt tylko w if: w HLSL "?:" liczy obie gałęzie.
float3 displacedVertex(float3 worldPos, float3 worldNormal, uint heightTex, float3 bary, float2 uv0, float2 uv1,
                       float2 uv2, float2 uv, float4 factors, float height, float midLevel)
{
    if (height <= 0.0)
        return worldPos;
    const float lod = displacementLod(heightTex, bary, uv0, uv1, uv2, factors);
    return displacePoint(worldPos, worldNormal, heightTex, uv, lod, height, midLevel);
}
