import shared.lighting.light_types;

import shared.frame.globals;   // UBO klatki, tablica tekstur bindless i jej sampler (wspólne dla wszystkich shaderów)
import shared.frame.bindless;
import shared.frame.debug_views;


[[vk::binding(0, 1)]] Texture3D<float4> fogVolume;
[[vk::binding(0, 1)]] SamplerState volumeSampler;

struct PushConstants
{
    uint sceneDepthTexIndex; // głębia sceny (bindless "ocean_scene_depth") — obejmuje też obiekty forward
    float fogRadius;
    float waterLevel;        // wysokość powierzchni wody (mapa: ocean.waterLevel)
    uint hasWater;           // 1 - mapa ma ocean
};
[[vk::push_constant]] ConstantBuffer<PushConstants> push;

struct VertexOutput
{
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
};

// Trójkąt na cały ekran bez bufora wierzchołków: z numeru wierzchołka 0,1,2 powstają UV (0,0), (2,0), (0,2) -
// jeden trójkąt większy niż ekran, przycięty do niego (tańszy niż dwa trójkąty prostokąta).
VertexOutput vertexMain(uint vid : SV_VertexID)
{
    VertexOutput o;
    o.uv = float2((vid << 1) & 2, vid & 2);
    o.position = float4(o.uv * float2(2.0, 2.0) + float2(-1.0, -1.0), 0.0, 1.0);
    return o;
}

// Mgła dla piksela: odległość do sceny z bufora głębokości -> plaster froxeli -> rozproszone światło i
// przepuszczalność zsumowane do tego miejsca; wynik mieszany z obrazem (kolor * przepuszczalność + światło).
float4 fragmentMain(VertexOutput input) : SV_Target0
{
    // Podgląd danych powierzchni (panel F6, debugView 1..kDebugLastSurfaceView - globals.slang): bez mgły.
    if (debugView != 0u && debugView <= kDebugLastSurfaceView) discard;
    // Load zamiast Sample: bez filtrowania głębi (nie każdy format depth wspiera filtr liniowy).
    float depth = textures[push.sceneDepthTexIndex].Load(int3(int2(input.position.xy), 0)).r;

    // Macierz projekcji odwraca już Y pod Vulkana: NDC = uv * 2 - 1 (jak w ocean.slang).
    float2 ndc = input.uv * 2.0 - 1.0;
    float maxDist = max(push.fogRadius, 0.001);

    // Niebo (depth = 1): mgła na całej długości wolumenu. Geometria: do odległości od kamery.
    const bool sky = depth >= 0.99999;
    const float4 world = mul(invViewProj, float4(ndc, sky ? 1.0 : depth, 1.0));
    const float3 farPos = world.xyz / max(world.w, 0.00001);
    float distanceToScene = sky ? maxDist : length(farPos - cameraPos.xyz);

    // Woda: kopia głębi powstaje przed oceanem (ocean czyta ją do załamań), więc za wodą jest w niej dno albo niebo.
    // Promień skierowany w dół z kamery nad wodą kończy się na jej powierzchni - inaczej mgła liczyłaby się do dna
    // (płytko - przejaśnienia) albo przez cały wolumen (otwarte morze - woda zalana mgłą jak niebo).
    if (push.hasWater != 0u && cameraPos.y > push.waterLevel)
    {
        const float3 dir = normalize(farPos - cameraPos.xyz);
        if (dir.y < -1e-4)
            distanceToScene = min(distanceToScene, (cameraPos.y - push.waterLevel) / -dir.y);
    }
    // Plastry froxeli leżą w odległości t^2 * zasięg (fog_volume.slang) - stąd pierwiastek.
    const float t = sqrt(saturate(distanceToScene / maxDist));

    // rgb = światło rozproszone, a = transmitancja; blending: dst * a + rgb.
    float4 fogData = fogVolume.SampleLevel(volumeSampler, float3(input.uv, t), 0);
    return float4(fogData.rgb, 1.0 - fogData.a);
}
