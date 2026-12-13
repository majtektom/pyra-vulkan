// Bloom: poświata jasnych miejsc sceny HDR (słońce, odbicia, emisja). Dwa punkty wejścia:
//  - prefilterMain: z obrazu sceny (pełna rozdzielczość) bierze piksele jaśniejsze od progu i zapisuje
//    w połowie rozdzielczości (jasne miejsca zostają same - ciemne dają zero),
//  - blurMain: jedno przejście rozmycia Gaussa wzdłuż osi (direction = (1,0) albo (0,1)); wywoływane
//    naprzemiennie H/V na dwóch obrazach w połowie rozdzielczości (im więcej par, tym szersza poświata).
// Wynik dodaje przebieg końcowy (post/tonemap.slang) przed krzywą tonemapowania, więc na ekranie HDR
// poświata może być jaśniejsza od bieli papieru. Vertex shader wspólny z tonemapowaniem (tonemap.vert.spv).

[[vk::binding(0, 0)]] Texture2D<float4> source;
[[vk::binding(0, 0)]] SamplerState sourceSampler;

struct BloomPush
{
    float invSizeX;      // 1 / szerokość obrazu bloom (mapowanie piksela na UV)
    float invSizeY;      // 1 / wysokość obrazu bloom
    float dirX;          // kierunek rozmycia: 1,0 - poziomo, 0,1 - pionowo (prefilter: 0,0)
    float dirY;
    float threshold;     // jasność, od której zaczyna się poświata (1,0 = biel papieru)
    float knee;          // szerokość miękkiego progu (0 = ostre cięcie)
    float exposure;      // ekspozycja sceny - próg liczony na tych samych wartościach co tonemapowanie
    float pad;
};
[[vk::push_constant]] ConstantBuffer<BloomPush> push;

// Próg jasności: ciemne piksele dają zero, jasne zachowują całą jasność (miękkie przejście na `knee`).
float4 prefilterMain(float4 position : SV_Position) : SV_Target0
{
    const float2 uv = (position.xy + 0.5) * float2(push.invSizeX, push.invSizeY);
    const float3 c = max(source.SampleLevel(sourceSampler, uv, 0).rgb * push.exposure, 0.0);
    const float m = max(c.r, max(c.g, c.b));
    const float weight = saturate((m - push.threshold) / max(push.knee, 0.0001));
    return float4(c * weight, 1.0);
}

// Rozmycie Gaussa 9 próbkami (5 odległości, symetrycznie) wzdłuż jednej osi. Wagi jak w klasycznym
// filtrze separowalnym - suma = 1, więc poświata nie zmienia średniej jasności, tylko ją rozlewa.
float4 blurMain(float4 position : SV_Position) : SV_Target0
{
    const float2 uv = (position.xy + 0.5) * float2(push.invSizeX, push.invSizeY);
    const float2 step = float2(push.dirX * push.invSizeX, push.dirY * push.invSizeY);
    const float3 center = source.SampleLevel(sourceSampler, uv, 0).rgb * 0.2270270270;
    const float3 a = source.SampleLevel(sourceSampler, uv + step, 0).rgb +
                     source.SampleLevel(sourceSampler, uv - step, 0).rgb;
    const float3 b = source.SampleLevel(sourceSampler, uv + step * 2.0, 0).rgb +
                     source.SampleLevel(sourceSampler, uv - step * 2.0, 0).rgb;
    const float3 c = source.SampleLevel(sourceSampler, uv + step * 3.0, 0).rgb +
                     source.SampleLevel(sourceSampler, uv - step * 3.0, 0).rgb;
    const float3 d = source.SampleLevel(sourceSampler, uv + step * 4.0, 0).rgb +
                     source.SampleLevel(sourceSampler, uv - step * 4.0, 0).rgb;
    const float3 sum = center + a * 0.1945945946 + b * 0.1216216216 + c * 0.0540540541 + d * 0.0162162162;
    return float4(sum, 1.0);
}
