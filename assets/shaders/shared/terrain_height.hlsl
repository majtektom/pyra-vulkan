#ifndef SHARED_TERRAIN_HEIGHT_HLSL
#define SHARED_TERRAIN_HEIGHT_HLSL

/**
 * Wysokość terenu teselowanego w punkcie siatki (x, z w układzie lokalnym terenu).
 *
 * Wspólna dla shadera terenu (ekran) i shadera map cieni terenu - dzięki temu cień powstaje
 * z dokładnie tej samej powierzchni, którą widać. Próbka w środku teksela (wierzchołek siatki CPU
 * w punkcie ix * scaleXZ ma wysokość teksela ix) i zawsze mip 0 (pełna szczegółowość).
 *
 * @param heightmap  tekstura mapy wysokości (0..1 = 0..255 jednostek mapy)
 * @param worldSize  szerokość terenu w jednostkach (rozmiar mapy * scaleXZ)
 * @param scaleY     jednostki świata na jednostkę mapy
 */
float terrainHeightAt(Texture2D heightmap, SamplerState samp, float2 posXZ, float worldSize, float scaleY)
{
    uint w, h;
    heightmap.GetDimensions(w, h);
    float2 uv = posXZ / max(worldSize, 0.0001) + 0.5 / float2(w, h);
    return heightmap.SampleLevel(samp, uv, 0.0).r * 255.0 * scaleY;
}

/**
 * Normalna terenu teselowanego w punkcie (x, z): różnice centralne wysokości z terrainHeightAt w odstępie JEDNEGO teksela.
 * Odstęp mniejszy niż teksel (dawniej 0,5 jednostki) na powierzchni interpolowanej liniowo między tekselami daje nachylenie
 * jednego teksela naraz - światło zmieniało się skokami i teren był w "schodki" z kwadratów tekseli. Ta sama funkcja wysokości
 * co położenie wierzchołka (z przesunięciem o pół teksela).
 */
float3 terrainNormalAt(Texture2D heightmap, SamplerState samp, float2 posXZ, float worldSize, float scaleY)
{
    uint w, h;
    heightmap.GetDimensions(w, h);
    const float texel = worldSize / max(float(w), 1.0);
    const float hL = terrainHeightAt(heightmap, samp, posXZ - float2(texel, 0.0), worldSize, scaleY);
    const float hR = terrainHeightAt(heightmap, samp, posXZ + float2(texel, 0.0), worldSize, scaleY);
    const float hD = terrainHeightAt(heightmap, samp, posXZ - float2(0.0, texel), worldSize, scaleY);
    const float hU = terrainHeightAt(heightmap, samp, posXZ + float2(0.0, texel), worldSize, scaleY);
    return normalize(float3(hL - hR, 2.0 * texel, hD - hU));
}

/**
 * Podział krawędzi trójkąta terenu przy teselacji (współczynnik SV_TessFactor). Zależy TYLKO od krawędzi - jej długości i
 * odległości jej środka od kamery - więc dwa trójkąty dzielące krawędź (także z sąsiednich węzłów o różnym LOD) tną ją
 * identycznie i na granicy nie ma szczelin. Środek liczony symetrycznie (a + b), żeby obie strony dostały ten sam wynik.
 *
 * Docelowa długość kawałka: odstęp tekseli mapy wysokości / level blisko kamery (do `fullDistance`), dalej rośnie
 * z kwadratem odległości. Używają jej shader terenu (ekran) i shader cieni terenu - ta sama geometria.
 *
 * @param a, b          końce krawędzi (układ lokalny terenu)
 * @param model         macierz terenu (do odległości od kamery w świecie)
 * @param level         podział krawędzi długości jednego teksela blisko kamery (poziom teselacji)
 * @param fullDistance  do tej odległości [jednostki świata] pełna teselacja
 */
float terrainEdgeTess(float3 a, float3 b, float4x4 model, Texture2D heightmap, float worldSize, float level, float fullDistance)
{
    uint w, h;
    heightmap.GetDimensions(w, h);
    const float texel = worldSize / max(float(w), 1.0);
    const float3 mid = mul(model, float4((a + b) * 0.5, 1.0)).xyz;
    const float dist = distance(mid, cameraPos.xyz);
    // Dalej od fullDistance kawałek rośnie z KWADRATEM odległości - w oddali teselacja szybko znika (jak dawniej, gdy dzielił
    // ją poziom LOD węzła), więc trójkątów nie przybywa.
    const float far = max(1.0, dist / max(fullDistance, 0.001));
    const float piece = texel * far * far / max(level, 1.0);
    return clamp(length(b - a) / piece, 1.0, 64.0);
}

#endif
