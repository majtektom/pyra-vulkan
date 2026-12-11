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
 * identycznie i na granicy nie ma szczelin. Środek i długość liczone symetrycznie (a + b, |b - a|), żeby obie strony
 * dostały ten sam wynik.
 *
 * Kawałek ma mieć na ekranie ok. edgePixels pikseli (domyślnie 12): krawędź rzutujemy przez odległość jej środka od kamery (tak
 * rzutuje się kulę - działa też dla krawędzi za kamerą i z boku kadru). Dzięki temu gęstość siatki na ekranie jest
 * stała: blisko trójkąty są małe w świecie, w oddali duże, a nie "pełne" w trybie siatki. Nigdy drobniej niż teksel
 * mapy wysokości - wysokość jest interpolowana dwuliniowo między tekselami, więc mniejsze trójkąty nie dodają kształtu.
 * W oddali kawałek rośnie: dalej niż odległość, w której teksel ma edgePixels pikseli, docelowa długość kawałka rośnie
 * proporcjonalnie do odległości (2x dalej = 2x dłuższy kawałek na ekranie). Odległe zbocza są małe i często za mgłą,
 * a stałe 12 px w trybie siatki wyglądało jak pełna powierzchnia - siatka ma się upraszczać z odległością.
 * Kamerę bierzemy z UBO klatki, także w przebiegu cieni (terrain_shadow) - cień ma tę samą geometrię co ekran.
 *
 * @param a, b        końce krawędzi (układ lokalny terenu)
 * @param model       macierz terenu
 * @param worldSize   szerokość terenu w jednostkach (do rozmiaru teksela)
 * @param edgePixels  docelowa długość kawałka na ekranie [piksele] (Terrain: 48 / poziom teselacji)
 */
float terrainEdgeTess(float3 a, float3 b, float4x4 model, Texture2D heightmap, float worldSize, float edgePixels)
{
    uint w, h;
    heightmap.GetDimensions(w, h);
    const float texel = worldSize / max(float(w), 1.0);
    const float3 wa = mul(model, float4(a, 1.0)).xyz;
    const float3 wb = mul(model, float4(b, 1.0)).xyz;
    const float dist = max(distance((wa + wb) * 0.5, cameraPos.xyz), 0.001);
    // Pikseli na jednostkę świata w tej odległości: proj[1][1] = 1 / tan(pół kąta widzenia), wysokość obrazu = 1 / screenTexelY.
    const float pixelsPerUnit = abs(proj[1][1]) * 0.5 / (max(screenTexelY, 1e-6) * dist);
    const float targetPixels = max(edgePixels, 0.5);
    // Ile razy dalej jesteśmy niż odległość, w której teksel ma targetPixels pikseli (blisko: 1).
    const float farScale = max(1.0, targetPixels / max(texel * pixelsPerUnit, 1e-4));
    const float pieces = distance(wa, wb) * pixelsPerUnit / (targetPixels * farScale);
    const float maxPieces = clamp(length(b - a) / texel, 1.0, 64.0);
    return clamp(pieces, 1.0, maxPieces);
}

#endif
