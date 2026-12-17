// =====================================================================================
// Opis powierzchni w punkcie - to, co shader obiektu wie o materiale. Oświetlenie (shared/lighting/surface_lighting.slang)
// i zapis G-Buffera (shared/material/gbuffer_output.slang) dostają tę samą strukturę, więc shader obiektu wypełnia ją raz,
// a sposób rysowania (deferred / forward) jest osobną sprawą.
// =====================================================================================
struct SurfaceData
{
    float3 albedo;      // kolor bazowy
    float alpha;        // przezroczystość (forward; w G-Buffer obiekt jest nieprzezroczysty)
    float metallic;
    float roughness;
    float ao;           // ocienienie otoczenia
    float3 emissive;    // samozjarzenie
    float3 normal;      // normalna w przestrzeni świata (znormalizowana)
    float3 worldPos;
    float clearcoat;            // warstwa lakieru nad powierzchnią (0 - brak), Material::clearcoat
    float clearcoatRoughness;   // jej chropowatość
    // Tylko shadery forward (w G-Bufferze nie ma na nie miejsca):
    float3 sheenColor;          // meszek tkaniny (0 - brak)
    float sheenRoughness;
    float subsurface;           // rozpraszanie podpowierzchniowe 0..1
    float iridescence;          // opalizacja 0..1
    float iridescenceThickness; // grubość cienkiej warstwy w nm
    float anisotropy;           // metal szczotkowany 0..1 (0 - zwykły, okrągły odblask)
    float3 anisotropyDirection; // kierunek rozciągnięcia odblasku w świecie (styczny do powierzchni, znormalizowany)
    // Tylko deferred - wyniki śledzenia promieni dla tego piksela (shared/raytracing/rt_lighting.slang, readRayTracing):
    uint rtFlags;               // bit 0 - rtIrradiance ważne, bit 1 - rtShadowMask/rtCluster ważne, bit 2 - rtReflection
    uint3 rtShadowMask;         // cienie RT: bit k = k-te światło listy klastra widzi punkt (84 bity)
    uint rtCluster;             // klaster, z którego wzięto listę świateł do maski
    float4 rtSoft;              // miękkie cienie RT: do 4 świateł w półcieniu i ich widoczność (rtShadowValue)
    float3 rtIrradiance;        // oświetlenie RT: światło otoczenia zebrane promieniami (zamiast ambientLight x GTAO)
    float4 rtReflection;        // odbicia RT: rgb * waga, a - waga (0 - tylko mapa nieba); zamiast IBL w environmentSpecular
};

// Powierzchnia z wartościami domyślnymi: biała, matowa, bez efektów dodatkowych. Shader zaczyna od niej i nadpisuje
// to, co zna - nowe pole SurfaceData wystarczy dopisać tutaj, a nie w każdym shaderze.
SurfaceData surfaceDefaults()
{
    SurfaceData s;
    s.albedo = float3(1.0, 1.0, 1.0);
    s.alpha = 1.0;
    s.metallic = 0.0;
    s.roughness = 1.0;
    s.ao = 1.0;
    s.emissive = float3(0.0, 0.0, 0.0);
    s.normal = float3(0.0, 1.0, 0.0);
    s.worldPos = float3(0.0, 0.0, 0.0);
    s.clearcoat = 0.0;
    s.clearcoatRoughness = 0.0;
    s.sheenColor = float3(0.0, 0.0, 0.0);
    s.sheenRoughness = 0.5;
    s.subsurface = 0.0;
    s.iridescence = 0.0;
    s.iridescenceThickness = 400.0;
    s.anisotropy = 0.0;
    s.anisotropyDirection = float3(1.0, 0.0, 0.0);
    s.rtFlags = 0u;
    s.rtShadowMask = uint3(0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu);
    s.rtCluster = 0u;
    s.rtSoft = float4(0.0, 0.0, 0.0, 0.0);
    s.rtIrradiance = float3(0.0, 0.0, 0.0);
    s.rtReflection = float4(0.0, 0.0, 0.0, 0.0);
    return s;
}

// Mapowanie normalnych bez tangentów w wierzchołkach: układ TBN liczony z pochodnych ekranowych (ddx/ddy)
// pozycji i UV - zmiana pozycji i UV między sąsiednimi pikselami wyznacza kierunki styczne.
// normalTex: odczyt z mapy normalnych w [0, 1]; bump: siła (0 = bez zmian).
float3 perturbNormal(float3 N, float3 worldPos, float2 uv, float3 normalTex, float bump)
{
    if (bump <= 0.001) return N;
    float3 n = normalTex * 2.0 - 1.0;
    n.xy *= bump;
    n = normalize(n);
    float3 dp1 = ddx(worldPos);
    float3 dp2 = ddy(worldPos);
    float2 duv1 = ddx(uv);
    float2 duv2 = ddy(uv);
    float r = 1.0 / (duv1.x * duv2.y - duv1.y * duv2.x + 0.0001);
    float3 tRaw = (dp1 * duv2.y - dp2 * duv1.y) * r;
    float3 tProj = tRaw - N * dot(N, tRaw);
    float lenSq = dot(tProj, tProj);
    if (lenSq <= 0.00001) return N;
    float3 T = tProj / sqrt(lenSq);
    float3 B = cross(N, T);
    return normalize(mul(n, float3x3(T, B, N)));
}
