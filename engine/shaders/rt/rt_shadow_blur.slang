// =====================================================================================
// Miękkie cienie RT, krok 3 (po mainShadowWindow w rt_shadow_window.slang): rozmycie półcienia z promieniem piksela.
// Wynik (obraz shadowBlur) czyta deferred przez rtShadowValue (shared/raytracing/rt_lighting.slang).
// =====================================================================================

import rt.rt_common;
import rt.rt_pixel_common;
import rt.rt_push_common;
import rt.rt_shadow_common;
import shared.frame.globals;
import shared.raytracing.rt_shadow_encoding;

// Miękkie cienie, krok 3: rozmycie półcienia z promieniem piksela (shadowBlurRadius z mainShadowWindow: 1-3 px wg
// szerokości półcienia; wagi namiotowe, np. promień 3: 1 2 3 4 3 2 1). 16 kawałków tarczy z okna 4 x 4 to tylko
// 16 poziomów i ziarno na szerokim półcieniu (cień daleko od rzucającego); stałe rozmycie albo zostawiało ziarno
// (5 x 5), albo rozmywało też cień przy styku (7 x 7). Grupa 8 x 8 wczytuje kafelek 14 x 14 (obwódka 3) do pamięci
// grupy raz, potem rozmywa rozdzielnie: poziomo 14 wierszy x 8 kolumn do pamięci grupy (promień wpisu), pionowo do
// wyniku (promień piksela). Kafelki bez półcienia (znacznik kafelka z mainShadowWindow) nic nie wczytują i zapisują 0.
// Próby: promień do 5 px (kafelek 18 x 18) - obraz prawie ten sam, a rozmycie 2 razy droższe (+0,3 ms); 8 dodatkowych
// promieni na piksel półcienia - podobnie gładko, ale 0,7-1,5 ms więcej w 15 i 08 (las to półcień prawie wszędzie).
// Sąsiad liczy się, gdy leży na płaszczyźnie piksela i ma ten sam klaster (dla świateł kierunkowych - dowolny). Wartość sąsiada dla światła k: jego kanał
// z tym światłem, a gdy sąsiad nie ma półcienia dla k - jego ostry bit (0 albo 1), więc półcień płynnie przechodzi
// w pełny cień i pełne światło. Wynik czyta deferred (rtShadowValue).
static const uint kBlurRadius = kMaxShadowBlurRadius;   // największy promień (rt_shadow_common.slang)
static const uint kBlurTile = 8u + 2u * kBlurRadius;   // 14
groupshared float4 blurSoft[kBlurTile * kBlurTile];
groupshared uint3 blurMask[kBlurTile * kBlurTile];
groupshared uint blurCluster[kBlurTile * kBlurTile];
groupshared float4 blurPlane[kBlurTile * kBlurTile];   // xyz - normalna, w - głębokość (0 - tło)
groupshared float3 blurPos[kBlurTile * kBlurTile];
groupshared float blurRadius[kBlurTile * kBlurTile];   // promień rozmycia wpisu (0 - bez półcienia)
groupshared float4 blurRow[kBlurTile * 8u];            // po rozmyciu poziomym: wiersze kafelka x kolumny grupy

// Wartość światła k u sąsiada: jego kanał z tym światłem (soft), inaczej ostry bit z maski.
float neighborVisibility(float4 soft, uint3 mask, uint k)
{
    float v = float(rtMaskBit(mask, k));
    [unroll]
    for (uint j = 0u; j < 4u; ++j)
        if (soft[j] != 0.0 && rtSoftIs(soft[j], k)) v = rtSoftVisibility(soft[j]);
    return v;
}

// Czy wpis kafelka t leży na tej samej powierzchni co wpis c (płaszczyzna c; tło się nie liczy). Klaster sprawdza
// blurLine osobno - sąsiad z innego klastra liczy się tylko dla świateł kierunkowych.
bool samePlane(uint c, uint t)
{
    if (blurPlane[t].w <= 0.0) return false;
    const float tolerance = 0.01 * blurPlane[c].w + 0.01;
    return abs(dot(blurPlane[c].xyz, blurPos[t] - blurPos[c])) <= tolerance;
}

// Rozmycie 1D wpisu c kafelka wzdłuż kroku stride (1 - poziomo, kBlurTile - pionowo) z promieniem radius: dla każdego
// z kanałów c średnia ważona sąsiadów na tej samej powierzchni (waga namiotowa radius + 1 - odległość). Wartości:
// blurSoft (poziomo) albo blurRow (pionowo - wtedy wiersz wokół rowCenter).
float4 blurLine(uint c, float4 own, int stride, bool vertical, uint rowCenter, float radius)
{
    uint4 lights = uint4(0u, 0u, 0u, 0u);
    [unroll]
    for (uint ch = 0u; ch < 4u; ++ch)
        if (own[ch] != 0.0) lights[ch] = rtSoftLight(own[ch]);
    float4 sum = float4(0.0, 0.0, 0.0, 0.0);
    float4 weightSum = float4(0.0, 0.0, 0.0, 0.0);   // osobno na kanał - sąsiad z innego klastra tylko dla kierunkowych
    [unroll]
    for (int o = -int(kBlurRadius); o <= int(kBlurRadius); ++o)
    {
        const float w = radius + 1.0 - abs(float(o));   // namiot, np. promień 3: 1 2 3 4 3 2 1
        if (w <= 0.0) continue;
        const uint t = uint(int(c) + o * stride);
        if (o != 0 && !samePlane(c, t)) continue;
        const bool sameCluster = blurCluster[t] == blurCluster[c];
        const float4 soft = vertical ? blurRow[uint(int(rowCenter) + o * 8)] : blurSoft[t];
        [unroll]
        for (uint ch = 0u; ch < 4u; ++ch)
        {
            if (own[ch] == 0.0 || !(sameCluster || lights[ch] < directionalLightCount)) continue;
            sum[ch] += w * neighborVisibility(soft, blurMask[t], lights[ch]);
            weightSum[ch] += w;
        }
    }
    float4 result = float4(0.0, 0.0, 0.0, 0.0);
    [unroll]
    for (uint ch = 0u; ch < 4u; ++ch)
        if (own[ch] != 0.0) result[ch] = rtEncodeSoft(lights[ch], sum[ch] / weightSum[ch]);
    return result;
}

// Grupa 8 x 8 pikseli: kafelek z obwódką do pamięci grupy, rozmycie poziome, potem pionowe do wyniku (opis na górze pliku).
[numthreads(8, 8, 1)]
void mainShadowBlur(uint3 id : SV_DispatchThreadID, uint3 group : SV_GroupID, uint thread : SV_GroupIndex)
{
    // Rozmywa się tylko piksel z własnym półcieniem, a taki leży w kafelku oznaczonym przez mainShadowWindow - grupa
    // bez znacznika (większość ekranu) zapisuje 0 bez wczytywania kafelka. Sąsiednie kafelki są tylko obwódką (próbki).
    // Warunek jest wspólny dla grupy, więc bariery niżej są bezpieczne.
    if (shadowTiles[group.xy] == 0.0)
    {
        if (id.x < rt.outWidth && id.y < rt.outHeight) shadowBlur[id.xy] = float4(0.0, 0.0, 0.0, 0.0);
        return;
    }

    const int2 tileOrigin = int2(group.xy * 8u) - int(kBlurRadius);
    for (uint i = thread; i < kBlurTile * kBlurTile; i += 64u)
    {
        const int2 q = tileOrigin + int2(int(i % kBlurTile), int(i / kBlurTile));
        uint cluster = 0xFFFFFFFFu;
        uint3 m = uint3(0u, 0u, 0u);
        float4 soft = float4(0.0, 0.0, 0.0, 0.0);
        float4 plane = float4(0.0, 1.0, 0.0, 0.0);
        float3 pos = float3(0.0, 0.0, 0.0);
        float radius = 0.0;
        if (all(q >= 0) && q.x < int(rt.outWidth) && q.y < int(rt.outHeight))
        {
            const float d = gbufferDepthIn.Load(int3(q, 0)).x;
            if (d > 0.0)
            {
                m = loadMask(q, cluster);
                soft = shadowWindow[q];
                pos = pixelWorldPosition(uint2(q), d);
                if (any(soft != 0.0))   // normalna i promień potrzebne tylko wpisom, które same się rozmywają
                {
                    plane = float4(normalize(gbufferNormalIn.Load(int3(q, 0)).xyz * 2.0 - 1.0), d);
                    radius = shadowBlurRadius[q];
                }
                else
                    plane.w = d;
            }
        }
        blurSoft[i] = soft;
        blurRadius[i] = radius;
        blurMask[i] = m;
        blurCluster[i] = cluster;
        blurPlane[i] = plane;
        blurPos[i] = pos;
    }
    GroupMemoryBarrierWithGroupSync();

    // Poziomo: wszystkie kBlurTile wierszy kafelka (obwódka pionowa też), 8 kolumn grupy.
    for (uint i = thread; i < kBlurTile * 8u; i += 64u)
    {
        const uint c = (i / 8u) * kBlurTile + (i % 8u) + kBlurRadius;
        const float4 own = blurSoft[c];
        float4 row = own;
        if (any(own != 0.0)) row = blurLine(c, own, 1, false, 0u, blurRadius[c]);
        blurRow[i] = row;
    }
    GroupMemoryBarrierWithGroupSync();

    // Pionowo z wyników poziomych - wynik piksela.
    const uint2 p = id.xy;
    if (p.x >= rt.outWidth || p.y >= rt.outHeight) return;
    const uint2 local = p - group.xy * 8u;
    const uint c = (local.y + kBlurRadius) * kBlurTile + local.x + kBlurRadius;
    const uint rowCenter = (local.y + kBlurRadius) * 8u + local.x;
    const float4 own = blurRow[rowCenter];
    float4 result = own;
    if (any(own != 0.0)) result = blurLine(c, own, int(kBlurTile), true, rowCenter, blurRadius[c]);
    shadowBlur[p] = result;
}
