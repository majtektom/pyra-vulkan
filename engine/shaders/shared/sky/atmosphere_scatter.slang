// =====================================================================================
// Rozpraszanie światła w atmosferze planety: Rayleigh (niebieskie niebo, czerwone zachody) i Mie (zamglenie i poświata
// wokół słońca). Wspólne dla atmosfery planet w grach kosmicznych (space/atmosphere.slang) i kopuły nieba (skydome).
//
// Dla każdego piksela idziemy wzdłuż promienia przez kulę atmosfery i w każdym punkcie pytamy: ile światła słońca tu
// dociera (gęstość powietrza po drodze do słońca) i ile z niego rozprasza się w stronę oka. Ten sam rachunek daje niebo
// widziane z ziemi, zamglone odległe góry, poświatę na krawędzi planety z orbity i zachód słońca - bez tabel kolorów.
// Odpowiednik na CPU (barwa słońca i otoczenia dla oświetlenia sceny): engine/render/sky_atmosphere.h.
// =====================================================================================

struct AtmosphereLayer
{
    float3 center;      // środek planety względem kamery [m]
    float radius;       // promień poziomu 0
    float height;       // grubość atmosfery
    float scaleHeight;  // co tyle metrów gęstość spada e razy
    float3 rayleigh;    // rozpraszanie Rayleigha na poziomie 0 [1/m] dla R, G, B (niebieski najsilniej)
    float mie;          // rozpraszanie Mie (pył, kropelki) [1/m]
    float mieG;         // kierunkowość Mie: 0 - równo we wszystkie strony, blisko 1 - silna poświata wokół słońca
};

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

// Światło rozproszone na odcinku promienia [0, tScene] w atmosferze (light) i przepuszczalność (transmittance):
// obraz za atmosferą = obraz * transmittance + light. sunDir - kierunek do słońca, sunIntensity - jego natężenie,
// jitter - drobne przesunięcie próbek (-0,35..0,35), które ukrywa paski na gradientach.
void scatterAtmosphere(AtmosphereLayer a, float3 dir, float tScene, float jitter, float3 sunDir, float sunIntensity,
                       inout float3 light, inout float3 transmittance)
{
    float t0, t1;
    if (!sphereHit(a.center, a.radius + a.height, dir, t0, t1)) return;
    t0 = max(t0, 0.0);
    t1 = min(t1, tScene);
    if (t1 <= t0) return;

    float cosS = dot(dir, sunDir);
    float phaseR = 0.0596831 * (1.0 + cosS * cosS);
    float g2 = a.mieG * a.mieG;
    float phaseM = 0.0795775 * (1.0 - g2) / pow(max(1e-4, 1.0 + g2 - 2.0 * a.mieG * cosS), 1.5);

    // Na odcinku znacznie krótszym niż skala wysokości powietrze prawie się nie zmienia (statek, pobliski teren) - kilka
    // próbek daje to samo co komplet. Od dwóch skal wysokości w górę (niebo, dal, planeta z orbity) - pełne 24.
    const int steps = int(ceil(lerp(5.0, 24.0, saturate((t1 - t0) / (2.0 * a.scaleHeight)))));
    float3 sum = float3(0, 0, 0);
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
        float3 p = dir * t - a.center;
        float r = length(p);
        float h = max(0.0, r - a.radius);
        float rho = exp(-h / a.scaleHeight);
        depthView += rho * dt;
        float mu = dot(p, sunDir) / r;
        float depthSun = rho * a.scaleHeight * chapman(r / a.scaleHeight, mu);
        float3 tau = a.rayleigh * (depthView + depthSun) + a.mie * 1.1 * (depthView + depthSun);
        sum += exp(-tau) * rho * dt;
    }
    float3 L = sunIntensity * sum * (a.rayleigh * phaseR + a.mie * phaseM);
    float3 T = exp(-(a.rayleigh + a.mie * 1.1) * depthView);
    light = light * T + L;
    transmittance *= T;
}

// Przepuszczalność powietrza na drodze do słońca z wysokości altitude nad poziomem 0 - barwa światła słońca
// (biała w południe, pomarańczowa i czerwona przy horyzoncie). mu - sinus wysokości słońca nad horyzontem.
float3 sunTransmittance(AtmosphereLayer a, float altitude, float mu)
{
    float r = a.radius + max(altitude, 0.0);
    float rho = exp(-max(altitude, 0.0) / a.scaleHeight);
    float depthSun = rho * a.scaleHeight * chapman(r / a.scaleHeight, mu);
    return exp(-(a.rayleigh + a.mie * 1.1) * depthSun);
}
