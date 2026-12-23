// Rzut punktu świata na mapę cieni: przesunięcie wzdłuż normalnej (normal offset), bias głębokości,
// współrzędne w mapie (kaskada słońca, reflektor albo ściana kostki światła punktowego) i kafelek atlasu.
// Wynik to ShadowLookup - wszystko, czego potrzebuje filtr PCF (shared/shadows/shadow_filter.slang), żeby
// porównać głębokości. Sam wybór kaskady i zanikanie cienia są w shared/shadows/shadow_pcf.slang.
import shared.lighting.light_types;
import shared.frame.globals;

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
float shadowRangeFraction(LightData light, float3 worldPos)
{
    return saturate(length(light.position.xyz - worldPos) / max(light.params.z * kLightReachFactor, 0.001));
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
float3 projectPointShadow(LightData light, float3 samplePos, out uint cubeFace)
{
    float3 D = samplePos - light.position.xyz;
    float3 a = abs(D);
    float3 F, U;
    if (a.x >= a.y && a.x >= a.z) { cubeFace = D.x > 0.0 ? 0u : 1u; F = float3(D.x > 0.0 ? 1.0 : -1.0, 0, 0); U = float3(0, 1, 0); }
    else if (a.y >= a.z)          { cubeFace = D.y > 0.0 ? 2u : 3u; F = float3(0, D.y > 0.0 ? 1.0 : -1.0, 0); U = float3(0, 0, 1); }
    else                          { cubeFace = D.z > 0.0 ? 4u : 5u; F = float3(0, 0, D.z > 0.0 ? 1.0 : -1.0); U = float3(0, 1, 0); }
    float3 side = normalize(cross(F, U));
    float3 up = cross(side, F);
    float d = max(dot(F, D), 1e-4);
    float farP = light.params.z * kLightReachFactor;   // tak daleko sięga kostka cieni
    float nearP = kPointShadowNear;
    return float3(dot(side, D) / d * 0.5 + 0.5, -dot(up, D) / d * 0.5 + 0.5,
                  farP / (farP - nearP) - farP * nearP / ((farP - nearP) * d));
}

/**
 * @brief Liczy położenie punktu w mapie cieni danego światła (i kaskady słońca).
 *
 * Kolejno: normal offset i bias zależne od typu światła i kąta padania, rzut do przestrzeni światła,
 * test "czy punkt jest w mapie", warstwa i kafelek atlasu, rozstaw filtra.
 * @param light Światło rzucające cień (direction.w: 1 - słońce, 2 - punktowe, inne - reflektor).
 * @param worldPos Pozycja świata cieniowanego piksela.
 * @param N Normalna powierzchni.
 * @param cascadeIndex Kaskada słońca (dla świateł lokalnych 0).
 */
ShadowLookup projectShadow(LightData light, float3 worldPos, float3 N, uint cascadeIndex)
{
    ShadowLookup r;

    // Wyznaczenie kierunku od piksela do światła (L); kierunek światła kierunkowego jest już jednostkowy (setLights).
    float3 L = (light.direction.w == 1.0)
        ? light.direction.xyz
        : normalize(light.position.xyz - worldPos);

    // Rozmiar mapy z UBO (mapy cieni są kwadratowe) - bez pytania tekstury o wymiary przy każdej próbce.
    const float shadowWidth = shadowMapSize;
    const float shadowHeight = shadowMapSize;

    float4x4 lightMatrix = light.lightViewProj[cascadeIndex];
    float ndotl = saturate(dot(N, L));
    float3 samplePos = worldPos;
    float bias;

    if (light.direction.w == 1.0)
    {
        // SŁOŃCE (rzut ortogonalny, kaskady).
        // Rozmiar teksela mapy cieni w jednostkach świata - odczytany z macierzy kaskady.
        // Wiersz 0 macierzy ortho*view to (1/r) * oś X światła, więc 1/|wiersz0| = r (połowa szerokości kaskady).
        // Dla kaskad dalekich teksel jest duży, dla bliskich mały - bias musi się z nim skalować.
        float rowLen = length(lightMatrix[0].xyz);
        float texelWorld = (rowLen > 1e-6) ? 2.0 / (rowLen * shadowWidth) : 0.05;

        // Normal offset: próbkujemy mapę cieni z punktu odsuniętego od powierzchni wzdłuż normalnej
        // o 1,5-4 teksele (więcej dla powierzchni ustawionych bokiem do światła). To usuwa
        // "shadow acne" - paski, w których powierzchnia zacienia samą siebie.
        float normalOffset = texelWorld * (1.5 + 2.5 * (1.0 - ndotl));
        samplePos = worldPos + N * normalOffset;

        // Bias głębokości w jednostkach teksela (wiersz 2 = skala głębokości NDC na jednostkę świata).
        // Rośnie dla powierzchni ustawionych bokiem do światła, bo próbki PCF obok środka trafiają
        // wtedy w wyraźnie inną głębokość powierzchni.
        float slope = sqrt(max(1.0 - ndotl * ndotl, 0.0)) / max(ndotl, 0.2);   // tan(kąta padania), ograniczony
        bias = texelWorld * (0.6 + 0.6 * slope) * length(lightMatrix[2].xyz);
    }
    else if (light.direction.w == 2.0)
    {
        // Światło punktowe: normal offset o ok. 1,5 teksela ściany kostki w odległości piksela od światła
        // (teksel rośnie z odległością: 2 * d / rozdzielczość ściany przy kącie 90 stopni).
        float faceRes = shadowWidth * 0.5 / 3.0;
        float dist = length(light.position.xyz - worldPos);
        samplePos = worldPos + N * (2.0 * dist / faceRes) * (1.0 + 1.5 * (1.0 - ndotl));
        bias = max(0.0004, 0.0015 * (1.0 - ndotl));
    }
    else
    {
        // Reflektor (rzut perspektywiczny): stały bias zależny od kąta padania.
        bias = max(0.0008, 0.0025 * (1.0 - ndotl));
    }

    float3 projCoords;
    uint cubeFace = 0u;
    if (light.direction.w == 2.0)
    {
        projCoords = projectPointShadow(light, samplePos, cubeFace);
    }
    else
    {
        // Przeliczenie pozycji świata piksela na przestrzeń projekcji światła (Light Space)
        float4 shadowPos = mul(lightMatrix, float4(samplePos, 1.0));
        projCoords = shadowPos.xyz / shadowPos.w; // Dzielenie przez w (perspektywa)
        // Transformacja współrzędnych NDC [-1.0, 1.0] na zakres tekstury [0.0, 1.0]
        projCoords.xy = projCoords.xy * 0.5 + 0.5;
    }

    // Punkty poza bryłą widoku światła nie są zacienione.
    r.inside = !(projCoords.z > 1.0)
            && !(projCoords.x < 0.0 || projCoords.x > 1.0 || projCoords.y < 0.0 || projCoords.y > 1.0);

    r.depth = projCoords.z - bias;
    r.texelSize = 1.0 / float2(shadowWidth, shadowHeight);
    // Odstęp próbek w tekselach (sampler sprzętowo uśrednia jeszcze 2x2). Światła lokalne: rośnie z
    // odległością od źródła - cień przy ognisku ostry, dalej coraz bardziej miękki.
    r.filterRadius = (light.direction.w != 1.0) ? lerp(0.75, 2.0, shadowRangeFraction(light, worldPos)) : 1.0;
    r.uv = projCoords.xy;
    r.uvMin = float2(0.0, 0.0);
    r.uvMax = float2(1.0, 1.0);

    if (light.direction.w == 1.0)
    {
        // Słońce: każda kaskada ma własną warstwę (position.w = pierwsza warstwa).
        r.layer = light.position.w + cascadeIndex;
    }
    else
    {
        // Światło lokalne: ćwiartka atlasu (params.w = numer ćwiartki 0..3: kolumna = slot % 2, wiersz = slot / 2).
        r.layer = light.position.w;
        uint slot = (uint)round(light.params.w);
        float2 atlasOrigin = float2(float(slot % 2u), float(slot / 2u)) * 0.5;
        float2 tileOrigin = atlasOrigin;
        float tileSize = 0.5;
        if (light.direction.w == 2.0)
        {
            // Punktowe: ćwiartka podzielona na kafelki 3x2 - po jednym na ścianę kostki.
            tileSize = 0.5 / 3.0;
            tileOrigin = atlasOrigin + float2(float(cubeFace % 3u), float(cubeFace / 3u)) * tileSize;
        }
        r.uv = tileOrigin + projCoords.xy * tileSize;
        // Próbki PCF nie mogą wyjść poza swój kafelek (tam jest cień innego światła albo innej ściany).
        r.uvMin = tileOrigin + r.texelSize;
        r.uvMax = tileOrigin + tileSize - r.texelSize;
    }
    return r;
}
