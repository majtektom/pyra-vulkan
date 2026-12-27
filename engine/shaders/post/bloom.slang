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

// Rozmycie Gaussa (wagi 0,227 / 0,195 / 0,122 / 0,054 / 0,016 na odległościach 0..4) wzdłuż jednej osi, suma wag = 1 - poświata
// nie zmienia średniej jasności, tylko ją rozlewa. uv leży na styku dwóch tekseli, więc filtr obejmuje 10 tekseli, a karta
// w jednym odczycie uśrednia dwa sąsiednie z dowolną wagą (filtr liniowy): 5 odczytów w odpowiednio dobranych miejscach
// daje dokładnie to samo co 9 zwykłych.
float4 blurMain(float4 position : SV_Position) : SV_Target0
{
    const float2 uv = (position.xy + 0.5) * float2(push.invSizeX, push.invSizeY);
    const float2 step = float2(push.dirX * push.invSizeX, push.dirY * push.invSizeY);
    const float3 center = source.SampleLevel(sourceSampler, uv, 0).rgb;
    const float3 a = source.SampleLevel(sourceSampler, uv + step * 1.8571428, 0).rgb +
                     source.SampleLevel(sourceSampler, uv - step * 1.8571428, 0).rgb;
    const float3 b = source.SampleLevel(sourceSampler, uv + step * 3.6875, 0).rgb +
                     source.SampleLevel(sourceSampler, uv - step * 3.6875, 0).rgb;
    return float4(center * 0.4216216216 + a * 0.2459459459 + b * 0.0432432432, 1.0);
}
