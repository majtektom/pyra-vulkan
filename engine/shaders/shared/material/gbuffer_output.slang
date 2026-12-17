import shared.material.surface;
import shared.frame.globals;   // view, proj - głębokość w układzie kamery i odtwarzanie pozycji
import shared.frame.debug_views;

// =====================================================================================
// Wyjście shaderów zapisujących G-Buffer (rendering odroczony). Każdy taki shader (zwykły gbuffer, teren)
// zwraca packGBuffer(powierzchnia) - jedno kodowanie danych, które czyta przebieg deferred.
// =====================================================================================
struct GBufferOutput
{
    float4 albedoMetallic : SV_Target0;     // RGB = albedo, A = metaliczność
    float4 normalRoughness : SV_Target1;    // RGB = normalna świata z [-1, 1] na [0, 1], A = chropowatość
    float4 occlusionEmissive : SV_Target2;  // R = AO, GBA = samozjarzenie
    float2 depthClearcoat : SV_Target3;     // X = głębokość w układzie kamery (0 - tło, nic nie narysowano), Y = lakier
};

// Zapis powierzchni do 4 tekstur G-Buffera: kolor + metaliczność, normalna (z -1..1 do 0..1) + chropowatość,
// zasłonięcie + świecenie, głębokość w układzie kamery (pełny float - z niej odtwarzamy pozycję świata z precyzją
// potrzebną cieniom) + lakier.
// Lakier: Y = 1 - bez lakieru, Y = 2 + siła (0..255) + chropowatość (0..255) / 256. Float 32-bitowy trzyma te
// liczby dokładnie.
float encodeClearcoat(float clearcoat, float roughness)
{
    if (clearcoat <= 0.0) return 1.0;
    return 2.0 + round(saturate(clearcoat) * 255.0) + round(saturate(roughness) * 255.0) / 256.0;
}

// Odczyt lakieru (odwrotność encodeClearcoat).
void decodeClearcoat(float w, out float clearcoat, out float roughness)
{
    clearcoat = 0.0;
    roughness = 0.0;
    if (w < 1.5) return;
    const float v = w - 2.0;
    const float strength = floor(v);
    clearcoat = strength / 255.0;
    roughness = round((v - strength) * 256.0) / 255.0;
}

// Zapis opisu powierzchni do celów G-Buffera (albedo, normalna, AO/emisja, głębokość + lakier) - oświetla go potem
// deferred. Każdy nieprzezroczysty shader materiału kończy się return packGBuffer(s).
GBufferOutput packGBuffer(SurfaceData s)
{
    GBufferOutput o;
    o.albedoMetallic = float4(s.albedo, s.metallic);
    o.normalRoughness = float4(s.normal * 0.5 + 0.5, s.roughness);
    // Podgląd overdrawu: cel normalnej dostaje 1, a potoki w tym trybie DODAJĄ go do bufora (mieszanie ONE + ONE,
    // Renderer::setDebugView przebudowuje potoki) - po przebiegu cel 1 trzyma liczbę fragmentów na piksel.
    // Gałąź zależy tylko od UBO, bez zapisu do pamięci, więc test głębokości dalej idzie przed shaderem (early-Z).
    if (debugView == kDebugOverdraw) o.normalRoughness = float4(1.0, 1.0, 1.0, 1.0);
    o.occlusionEmissive = float4(s.ao, s.emissive);
    // Kamera patrzy w -Z swojego układu, więc głębokość (odległość wzdłuż osi widzenia) = -z.
    o.depthClearcoat = float2(-mul(view, float4(s.worldPos, 1.0)).z, encodeClearcoat(s.clearcoat, s.clearcoatRoughness));
    return o;
}

// Pozycja świata piksela G-Buffera z jego głębokości w układzie kamery (odwrotność zapisu w packGBuffer). uv - środek
// piksela 0..1. Promień piksela w układzie kamery wynika wprost z macierzy rzutu (perspektywa: x_ndc = (P00 x + P02 z)
// / -z), więc nie potrzeba odwracania macierzy; potem obrót z układu kamery do świata i przesunięcie o kamerę.
// Liczymy względem kamery (małe liczby), nie przez invViewProj: punkt bliskiej płaszczyzny ma współrzędne ~300 i
// ułamki milimetra kierunku giną w zaokrągleniu - cienie dostałyby "schodki" (shadow acne).
float3 gbufferWorldPosition(float2 uv, float viewDepth)
{
    const float2 ndc = uv * 2.0 - 1.0;
    const float3 viewPos = float3((ndc.x + proj[0][2]) / proj[0][0] * viewDepth,
                                  (ndc.y + proj[1][2]) / proj[1][1] * viewDepth,
                                  -viewDepth);
    // view = [R | -R c]: świat = c + R^T * pozycja w kamerze (mul(wektor, macierz) = transpozycja razy wektor).
    return cameraPos.xyz + mul(viewPos, (float3x3)view);
}
