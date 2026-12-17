import shared.frame.globals;   // UBO klatki, tablica tekstur (głębokość sceny)
import shared.sky.atmosphere_scatter;   // rozpraszanie Rayleigha i Mie (wspólne ze skydome)
import shared.frame.bindless;

// =====================================================================================
// Atmosfera planet: rozpraszanie Rayleigha (niebieskie niebo, czerwone zachody) i Mie (zamglenie wokół słońca).
//
// Dla każdego piksela idziemy wzdłuż promienia przez kulę atmosfery i w każdym punkcie pytamy: ile światła słońca tu
// dociera (gęstość powietrza po drodze do słońca) i ile z niego rozprasza się w stronę oka. Ten sam rachunek daje niebo
// widziane z ziemi, zamglone odległe góry, niebieską poświatę na krawędzi planety z orbity i zachód słońca.
//
// Przebieg czyta głębokość sceny (gdzie kończy się promień) i miesza wynik premultiplied:  obraz * przepuszczalność + światło.
//
// SKALOWANE ODLEGŁOŚCI: gra rysuje planety "bliżej i mniejsze" (ten sam kąt widzenia), żeby zmieścić się w dokładności
// bufora głębokości. Strefy (zones) mówią, przez ile pomnożyć odległość z bufora, żeby dostać prawdziwe metry.
// =====================================================================================

#define MAX_ATMOSPHERES 2

struct PushConstants
{
    float4 planet[MAX_ATMOSPHERES];     // xyz - środek względem kamery [m], w - promień poziomu 0
    float4 shape[MAX_ATMOSPHERES];      // x - grubość atmosfery, y - skala wysokości, z - rozpraszanie Mie, w - kierunkowość Mie (g)
    float4 rayleigh[MAX_ATMOSPHERES];   // rgb - współczynniki Rayleigha na poziomie 0 [1/m], w - siła (0 = wyłączona)
    float4 sun;                         // xyz - kierunek do słońca, w - natężenie
    float4 zones;                       // x - koniec strefy 1 (odl. z bufora), y - mnożnik, z - koniec strefy 2, w - mnożnik
    float4 misc;                        // x - indeks tekstury głębokości, y - do tej odległości obiekty są w skali 1, z - ekspozycja
};
[[vk::push_constant]] ConstantBuffer<PushConstants> push;

struct VertexOutput
{
    float4 position : SV_Position;
    [[vk::location(0)]] float2 ndc : TEXCOORD0;
};

// Trójkąt na cały ekran (z numeru wierzchołka).
VertexOutput vertexMain(uint vid : SV_VertexID)
{
    VertexOutput o;
    float2 uv = float2((vid << 1) & 2, vid & 2);
    o.ndc = uv * 2.0 - 1.0;
    o.position = float4(o.ndc, 0.0, 1.0);
    return o;
}

// Parametry k-tej atmosfery z push constants.
AtmosphereLayer layer(int k)
{
    AtmosphereLayer a;
    a.center = push.planet[k].xyz;
    a.radius = push.planet[k].w;
    a.height = push.shape[k].x;
    a.scaleHeight = push.shape[k].y;
    a.mie = push.shape[k].z;
    a.mieG = push.shape[k].w;
    a.rayleigh = push.rayleigh[k].rgb;
    return a;
}

// Atmosfera planet dla piksela: promień z kamery, przecięcie z kulą atmosfery każdej planety, rozpraszanie światła
// słońca na odcinku do sceny (albo do końca atmosfery); wynik nakładany na obraz.
float4 fragmentMain(VertexOutput input) : SV_Target0
{
    // Kierunek promienia: punkt tego piksela na bliskiej płaszczyźnie minus kamera.
    float4 nearPoint = mul(invViewProj, float4(input.ndc, 0.0, 1.0));
    float3 dir = normalize(nearPoint.xyz / nearPoint.w - cameraPos.xyz);

    // Odległość do sceny: głębokość -> punkt w świecie -> prawdziwe metry (strefy skali).
    float depth = textures[(uint)push.misc.x].Load(int3(int2(input.position.xy), 0)).r;
    float tScene = 1e12;
    bool background = depth >= 1.0;
    if (!background)
    {
        float4 world = mul(invViewProj, float4(input.ndc, depth, 1.0));
        float d = distance(world.xyz / world.w, cameraPos.xyz);
        if (d < push.misc.y) tScene = d;
        else if (d < push.zones.x) tScene = d * push.zones.y;
        else if (d < push.zones.z) tScene = d * push.zones.w;
    }

    // Szum niebieski udawany: drobne przesunięcie próbek ukrywa paski na gradientach.
    float jitter = (frac(52.9829189 * frac(dot(input.position.xy, float2(0.06711056, 0.00583715)))) - 0.5) * 0.7;
    float3 light = float3(0, 0, 0), transmittance = float3(1, 1, 1);
    // Atmosfery posortowane od dalszej do bliższej.
    for (int k = 0; k < MAX_ATMOSPHERES; ++k)
    {
        if (push.rayleigh[k].w > 0.0) scatterAtmosphere(layer(k), dir, tScene, jitter, push.sun.xyz, push.sun.w, light, transmittance);
    }
    float3 color = 1.0 - exp(-light * push.misc.z);
    float alpha = 1.0 - dot(transmittance, float3(0.333, 0.334, 0.333));
    // Jasne niebo zasłania gwiazdy (oko się do niego przyzwyczaja), choć powietrze jest przezroczyste.
    if (background) alpha = max(alpha, saturate(dot(color, float3(0.3, 0.5, 0.2)) * 9.0));
    return float4(color, alpha);
}
