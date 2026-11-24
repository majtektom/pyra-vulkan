#include "shared/globals.hlsl"   // UBO klatki, tablica tekstur (głębokość sceny)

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

[[vk::push_constant]] cbuffer PushConstants
{
    float4 planet[MAX_ATMOSPHERES];     // xyz - środek względem kamery [m], w - promień poziomu 0
    float4 shape[MAX_ATMOSPHERES];      // x - grubość atmosfery, y - skala wysokości, z - rozpraszanie Mie, w - kierunkowość Mie (g)
    float4 rayleigh[MAX_ATMOSPHERES];   // rgb - współczynniki Rayleigha na poziomie 0 [1/m], w - siła (0 = wyłączona)
    float4 sun;                         // xyz - kierunek do słońca, w - natężenie
    float4 zones;                       // x - koniec strefy 1 (odl. z bufora), y - mnożnik, z - koniec strefy 2, w - mnożnik
    float4 misc;                        // x - indeks tekstury głębokości, y - do tej odległości obiekty są w skali 1, z - ekspozycja
};

struct VertexOutput
{
    float4 position : SV_Position;
    [[vk::location(0)]] float2 ndc : TEXCOORD0;
};

VertexOutput vertexMain(uint vid : SV_VertexID)
{
    VertexOutput o;
    float2 uv = float2((vid << 1) & 2, vid & 2);
    o.ndc = uv * 2.0 - 1.0;
    o.position = float4(o.ndc, 0.0, 1.0);
    return o;
}

// Ilość powietrza na drodze do słońca z wysokości h (przybliżenie funkcji Chapmana): mu - kosinus kąta słońca od pionu.
// x = promień / skala wysokości. Gdy słońce jest pod horyzontem, droga biegnie przez gęste warstwy (albo przez planetę).
float chapman(float x, float mu)
{
    float c = sqrt(1.5707963 * x);
    if (mu >= 0.0) return c / ((c - 1.0) * mu + 1.0);
    float s = sqrt(max(0.0, 1.0 - mu * mu));
    float x0 = x * s;
    float c0 = sqrt(1.5707963 * x0);
    return 2.0 * c0 * exp(min(60.0, x - x0)) - c / ((c - 1.0) * -mu + 1.0);
}

// Wejście i wyjście promienia z kuli (wzór przez najbliższy punkt - dokładny także dla bardzo dalekich planet).
bool sphereHit(float3 center, float radius, float3 dir, out float t0, out float t1)
{
    float tca = dot(center, dir);
    float3 perp = center - dir * tca;
    float d2 = dot(perp, perp);
    t0 = t1 = 0.0;
    if (d2 > radius * radius) return false;
    float thc = sqrt(radius * radius - d2);
    t0 = tca - thc;
    t1 = tca + thc;
    return t1 > 0.0;
}

void scatter(int k, float3 dir, float tScene, float jitter, inout float3 light, inout float3 transmittance)
{
    float3 center = planet[k].xyz;
    float radius = planet[k].w;
    float height = shape[k].x, scaleH = shape[k].y, mie = shape[k].z, g = shape[k].w;
    float3 betaR = rayleigh[k].rgb;
    float t0, t1;
    if (!sphereHit(center, radius + height, dir, t0, t1)) return;
    t0 = max(t0, 0.0);
    t1 = min(t1, tScene);
    if (t1 <= t0) return;

    float cosS = dot(dir, sun.xyz);
    float phaseR = 0.0596831 * (1.0 + cosS * cosS);
    float g2 = g * g;
    float phaseM = 0.0795775 * (1.0 - g2) / pow(max(1e-4, 1.0 + g2 - 2.0 * g * cosS), 1.5);

    const int steps = 24;
    float3 sumR = float3(0, 0, 0), sumM = float3(0, 0, 0);
    float depthView = 0.0;
    float prev = t0;
    for (int i = 0; i < steps; ++i)
    {
        // Próbki gęściej przy kamerze, gdy stoimy w atmosferze (kwadratowo); z kosmosu równomiernie.
        float u1 = (i + 1.0) / steps;
        float w = t0 > 0.0 ? u1 : u1 * u1;
        float next = t0 + (t1 - t0) * w;
        float dt = next - prev;
        float t = prev + dt * (0.5 + jitter);
        prev = next;
        float3 p = dir * t - center;
        float r = length(p);
        float h = max(0.0, r - radius);
        float rho = exp(-h / scaleH);
        depthView += rho * dt;
        float mu = dot(p, sun.xyz) / r;
        float depthSun = rho * scaleH * chapman(r / scaleH, mu);
        float3 tau = betaR * (depthView + depthSun) + mie * 1.1 * (depthView + depthSun);
        float3 att = exp(-tau) * rho * dt;
        sumR += att;
        sumM += att;
    }
    float3 L = sun.w * (sumR * betaR * phaseR + sumM * mie * phaseM);
    float3 T = exp(-(betaR + mie * 1.1) * depthView);
    light = light * T + L;
    transmittance *= T;
}

float4 fragmentMain(VertexOutput input) : SV_Target0
{
    // Kierunek promienia: punkt tego piksela na bliskiej płaszczyźnie minus kamera.
    float4 nearPoint = mul(invViewProj, float4(input.ndc, 0.0, 1.0));
    float3 dir = normalize(nearPoint.xyz / nearPoint.w - cameraPos.xyz);

    // Odległość do sceny: głębokość -> punkt w świecie -> prawdziwe metry (strefy skali).
    float depth = textures[(uint)misc.x].Load(int3(int2(input.position.xy), 0)).r;
    float tScene = 1e12;
    bool background = depth >= 1.0;
    if (!background)
    {
        float4 world = mul(invViewProj, float4(input.ndc, depth, 1.0));
        float d = distance(world.xyz / world.w, cameraPos.xyz);
        if (d < misc.y) tScene = d;
        else if (d < zones.x) tScene = d * zones.y;
        else if (d < zones.z) tScene = d * zones.w;
    }

    // Szum niebieski udawany: drobne przesunięcie próbek ukrywa paski na gradientach.
    float jitter = (frac(52.9829189 * frac(dot(input.position.xy, float2(0.06711056, 0.00583715)))) - 0.5) * 0.7;
    float3 light = float3(0, 0, 0), transmittance = float3(1, 1, 1);
    // Atmosfery posortowane od dalszej do bliższej.
    for (int k = 0; k < MAX_ATMOSPHERES; ++k)
    {
        if (rayleigh[k].w > 0.0) scatter(k, dir, tScene, jitter, light, transmittance);
    }
    float3 color = 1.0 - exp(-light * misc.z);
    float alpha = 1.0 - dot(transmittance, float3(0.333, 0.334, 0.333));
    // Jasne niebo zasłania gwiazdy (oko się do niego przyzwyczaja), choć powietrze jest przezroczyste.
    if (background) alpha = max(alpha, saturate(dot(color, float3(0.3, 0.5, 0.2)) * 9.0));
    return float4(color, alpha);
}
