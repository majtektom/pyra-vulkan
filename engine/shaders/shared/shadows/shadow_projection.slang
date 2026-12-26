// Rzut punktu świata na mapę cieni: przesunięcie wzdłuż normalnej (normal offset), bias głębokości,
// współrzędne w mapie (kaskada słońca, reflektor albo ściana kostki światła punktowego) i kafelek atlasu.
// Wynik to ShadowLookup - wszystko, czego potrzebuje filtr PCF (shared/shadows/shadow_filter.slang), żeby
// porównać głębokości. Sam wybór kaskady i zanikanie cienia są w shared/shadows/shadow_pcf.slang.
import shared.lighting.light_types;
import shared.frame.globals;
import shared.frame.scene_lights;

/**
 * @brief Gdzie i z jaką głębokością szukać punktu w mapie cieni.
 *
 * inside == false: punkt leży poza bryłą widoku światła - nie ma cienia (wynik 1).
 * uvMin/uvMax ograniczają próbki do kafelka atlasu tego światła (sąsiednie kafelki to cień innego
 * światła albo innej ściany kostki).
 */
struct ShadowLookup
{
    bool inside;          ///< punkt mieści się w mapie cieni
    float2 uv;            ///< środek próbkowania w teksturze (już w kafelku atlasu)
    float layer;          ///< warstwa tablicy map cieni
    float depth;          ///< głębokość punktu w przestrzeni światła, już pomniejszona o bias
    float2 uvMin;         ///< najmniejsze dozwolone UV próbki (granica kafelka)
    float2 uvMax;         ///< największe dozwolone UV próbki
    float2 texelSize;     ///< rozmiar teksela mapy w UV
    float filterRadius;   ///< rozstaw próbek PCF w tekselach
};

/**
 * @brief Odległość punktu od światła lokalnego jako ułamek jego zasięgu: 0 przy źródle, 1 tam, gdzie
 * światło gaśnie (params.z * kLightReachFactor). Rozszerza filtr i wygasza cień przy końcu zasięgu.
 */
float shadowRangeFraction(uint lightIndex, float3 worldPos)
{
    return saturate(length(sceneLights[lightIndex].position.xyz - worldPos) / max(sceneLights[lightIndex].params.z * kLightReachFactor, 0.001));
}

/**
 * @brief Rzutuje punkt na ścianę kostki cieni światła punktowego.
 *
 * Kostka cieni: 6 widoków po 90 stopni (ten sam układ co pointShadowFaceMatrix w render/local_shadows.cpp).
 * Ściana = oś, wzdłuż której kierunek od światła do punktu jest najdłuższy; współrzędne jak w lookAt
 * (bok, góra, -przód) i perspective(90 st., near, far): głębokość = F/(F-n) - F*n / ((F-n) * d).
 * @param cubeFace Wyjście: numer ściany 0..5 (+X, -X, +Y, -Y, +Z, -Z) - wybiera kafelek atlasu.
 * @return (u, v, głębokość) w obrębie ściany.
 */
float3 projectPointShadow(uint lightIndex, float3 samplePos, out uint cubeFace)
{
    float3 D = samplePos - sceneLights[lightIndex].position.xyz;
    float3 a = abs(D);
    float3 F, U;
    if (a.x >= a.y && a.x >= a.z) { cubeFace = D.x > 0.0 ? 0u : 1u; F = float3(D.x > 0.0 ? 1.0 : -1.0, 0, 0); U = float3(0, 1, 0); }
    else if (a.y >= a.z)          { cubeFace = D.y > 0.0 ? 2u : 3u; F = float3(0, D.y > 0.0 ? 1.0 : -1.0, 0); U = float3(0, 0, 1); }
    else                          { cubeFace = D.z > 0.0 ? 4u : 5u; F = float3(0, 0, D.z > 0.0 ? 1.0 : -1.0); U = float3(0, 1, 0); }
    float3 side = normalize(cross(F, U));
    float3 up = cross(side, F);
    float d = max(dot(F, D), 1e-4);
    float farP = sceneLights[lightIndex].params.z * kLightReachFactor;   // tak daleko sięga kostka cieni
    float nearP = kPointShadowNear;
    return float3(dot(side, D) / d * 0.5 + 0.5, -dot(up, D) / d * 0.5 + 0.5,
                  farP / (farP - nearP) - farP * nearP / ((farP - nearP) * d));
}

/**
 * @brief Położenie punktu w mapie cieni słońca (rzut ortogonalny, jedna z kaskad).
 *
 * Słońce i światła lokalne mają osobne funkcje: jedna wspólna, z wyborem rodzaju światła w środku, trzymała w rejestrach
 * dane obu naraz (granice kafelka atlasu, ściany kostki...) i Intel musiał liczyć oświetlenie po 8 pikseli zamiast po 16.
 * @param lightIndex Numer światła w sceneLights - macierz kaskady czytamy wprost z bufora. Wybór light.lightViewProj[cascadeIndex]
 *        z kopii światła kazałby karcie trzymać w rejestrach wszystkie cztery macierze (64 liczby na piksel).
 * @param worldPos Pozycja świata cieniowanego piksela.
 * @param N Normalna powierzchni.
 * @param cascadeIndex Kaskada słońca.
 */
ShadowLookup projectSunShadow(uint lightIndex, float3 worldPos, float3 N, uint cascadeIndex)
{
    const float4x4 lightMatrix = sceneLights[lightIndex].lightViewProj[cascadeIndex];
    // Kierunek do słońca jest już jednostkowy (setLights).
    const float ndotl = saturate(dot(N, sceneLights[lightIndex].direction.xyz));

    // Rozmiar teksela mapy cieni w jednostkach świata - odczytany z macierzy kaskady.
    // Wiersz 0 macierzy ortho*view to (1/r) * oś X światła, więc 1/|wiersz0| = r (połowa szerokości kaskady).
    // Dla kaskad dalekich teksel jest duży, dla bliskich mały - bias musi się z nim skalować.
    const float rowLen = length(lightMatrix[0].xyz);
    const float texelWorld = (rowLen > 1e-6) ? 2.0 / (rowLen * shadowMapSize) : 0.05;

    // Normal offset: próbkujemy mapę cieni z punktu odsuniętego od powierzchni wzdłuż normalnej
    // o 1,5-4 teksele (więcej dla powierzchni ustawionych bokiem do światła). To usuwa
    // "shadow acne" - paski, w których powierzchnia zacienia samą siebie.
    const float3 samplePos = worldPos + N * (texelWorld * (1.5 + 2.5 * (1.0 - ndotl)));

    // Bias głębokości w jednostkach teksela (wiersz 2 = skala głębokości NDC na jednostkę świata).
    // Rośnie dla powierzchni ustawionych bokiem do światła, bo próbki PCF obok środka trafiają
    // wtedy w wyraźnie inną głębokość powierzchni.
    const float slope = sqrt(max(1.0 - ndotl * ndotl, 0.0)) / max(ndotl, 0.2);   // tan(kąta padania), ograniczony
    const float bias = texelWorld * (0.6 + 0.6 * slope) * length(lightMatrix[2].xyz);

    // Rzut ortogonalny: w = 1, bez dzielenia przez perspektywę.
    const float3 clip = mul(lightMatrix, float4(samplePos, 1.0)).xyz;
    ShadowLookup r;
    r.uv = clip.xy * 0.5 + 0.5;
    r.inside = clip.z <= 1.0 && all(r.uv >= 0.0) && all(r.uv <= 1.0);   // poza bryłą światła nie ma cienia
    r.depth = clip.z - bias;
    r.layer = sceneLights[lightIndex].position.w + cascadeIndex;   // każda kaskada ma własną warstwę
    r.uvMin = float2(0.0, 0.0);
    r.uvMax = float2(1.0, 1.0);
    r.texelSize = float2(1.0, 1.0) / shadowMapSize;
    r.filterRadius = 1.0;
    return r;
}

/**
 * @brief Położenie punktu w mapie cieni światła lokalnego: reflektor (rzut perspektywiczny) albo światło punktowe (kostka).
 *
 * Kolejno: normal offset i bias zależne od typu światła i kąta padania, rzut do przestrzeni światła,
 * test "czy punkt jest w mapie", kafelek atlasu, rozstaw filtra.
 * @param lightIndex Numer światła w sceneLights (direction.w: 2 - punktowe, inne - reflektor); pola czytane z bufora, nie z kopii.
 */
ShadowLookup projectLocalShadow(uint lightIndex, float3 worldPos, float3 N)
{
    const bool pointLight = sceneLights[lightIndex].direction.w == 2.0;
    const float3 toLight = sceneLights[lightIndex].position.xyz - worldPos;
    const float dist = length(toLight);
    const float ndotl = saturate(dot(N, toLight / max(dist, 1e-6)));

    float3 projCoords;
    uint cubeFace = 0u;
    float bias;
    if (pointLight)
    {
        // Normal offset o ok. 1,5 teksela ściany kostki w odległości piksela od światła
        // (teksel rośnie z odległością: 2 * d / rozdzielczość ściany przy kącie 90 stopni).
        const float faceRes = shadowMapSize * 0.5 / 3.0;
        const float3 samplePos = worldPos + N * (2.0 * dist / faceRes) * (1.0 + 1.5 * (1.0 - ndotl));
        bias = max(0.0004, 0.0015 * (1.0 - ndotl));
        projCoords = projectPointShadow(lightIndex, samplePos, cubeFace);
    }
    else
    {
        // Reflektor: stały bias zależny od kąta padania.
        bias = max(0.0008, 0.0025 * (1.0 - ndotl));
        const float4 shadowPos = mul(sceneLights[lightIndex].lightViewProj[0], float4(worldPos, 1.0));
        projCoords = shadowPos.xyz / shadowPos.w; // Dzielenie przez w (perspektywa)
        // Transformacja współrzędnych NDC [-1.0, 1.0] na zakres tekstury [0.0, 1.0]
        projCoords.xy = projCoords.xy * 0.5 + 0.5;
    }

    ShadowLookup r;
    // Punkty poza bryłą widoku światła nie są zacienione.
    r.inside = projCoords.z <= 1.0 && all(projCoords.xy >= 0.0) && all(projCoords.xy <= 1.0);
    r.depth = projCoords.z - bias;
    r.texelSize = float2(1.0, 1.0) / shadowMapSize;
    // Odstęp próbek w tekselach (sampler sprzętowo uśrednia jeszcze 2x2) rośnie z odległością od źródła -
    // cień przy ognisku ostry, dalej coraz bardziej miękki.
    r.filterRadius = lerp(0.75, 2.0, shadowRangeFraction(lightIndex, worldPos));

    // Ćwiartka atlasu (params.w = numer ćwiartki 0..3: kolumna = slot % 2, wiersz = slot / 2).
    r.layer = sceneLights[lightIndex].position.w;
    const uint slot = (uint)round(sceneLights[lightIndex].params.w);
    float2 tileOrigin = float2(float(slot % 2u), float(slot / 2u)) * 0.5;
    float tileSize = 0.5;
    if (pointLight)
    {
        // Punktowe: ćwiartka podzielona na kafelki 3x2 - po jednym na ścianę kostki.
        tileSize = 0.5 / 3.0;
        tileOrigin += float2(float(cubeFace % 3u), float(cubeFace / 3u)) * tileSize;
    }
    r.uv = tileOrigin + projCoords.xy * tileSize;
    // Próbki PCF nie mogą wyjść poza swój kafelek (tam jest cień innego światła albo innej ściany).
    r.uvMin = tileOrigin + r.texelSize;
    r.uvMax = tileOrigin + tileSize - r.texelSize;
    return r;
}
