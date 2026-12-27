// =====================================================================================
// Niebo nocne: gwiazdy w trzech warstwach jasności i droga mleczna, oraz tarcza słońca z poświatą. Wszystko jest funkcją
// kierunku patrzenia (nie współrzędnych kopuły), więc gwiazdy nie rozciągają się przy horyzoncie i nie "pływają" za kamerą.
// Wspólne dla nieba kosmosu (space/space_sky.slang) i kopuły nieba (skydome).
// =====================================================================================

import shared.math.noise;

// Jedna warstwa gwiazd: kierunek rzutujemy na ścianę sześcianu i dzielimy na komórki; w części komórek świeci punkt.
// Wielkość punktu dopasowana do piksela (pixel = zmiana kierunku na piksel), żeby gwiazdy nie migotały przy obrocie kamery.
float3 starLayer(float3 dir, float cells, float chance, float pixel)
{
    float3 a = abs(dir);
    float2 uv;
    float face;
    if (a.x > a.y && a.x > a.z) { uv = dir.yz / a.x; face = dir.x > 0 ? 1 : 2; }
    else if (a.y > a.z)         { uv = dir.xz / a.y; face = dir.y > 0 ? 3 : 4; }
    else                        { uv = dir.xy / a.z; face = dir.z > 0 ? 5 : 6; }
    float2 g = (uv * 0.5 + 0.5) * cells;
    float2 cell = floor(g);
    float h = hash13(float3(cell, face * 17.0 + cells));
    if (h > chance) return float3(0, 0, 0);
    float2 center = cell + 0.2 + 0.6 * float2(hash13(float3(cell, face + 3.7)), hash13(float3(cell, face + 9.1)));
    float d = length(g - center) / cells * 2.0;
    float brightness = pow(hash13(float3(cell, face + 21.0)), 3.0);
    float size = pixel * (0.75 + 0.9 * brightness);
    float s = exp(-d * d / (size * size)) * (0.25 + 1.3 * brightness);
    float temp = hash13(float3(cell, face + 44.0));
    float3 tint = lerp(float3(1.0, 0.82, 0.62), float3(0.70, 0.82, 1.0), temp);   // od ciepłych do chłodnych
    return s * lerp(float3(1, 1, 1), tint, 0.75);
}

// Same gwiazdy (stars - jasność). To punkty wielkości piksela, więc liczy się je zawsze w pełnej rozdzielczości.
float3 starField(float3 dir, float pixel, float stars)
{
    float3 c = float3(0.0, 0.0, 0.0);
    c += starLayer(dir, 42.0, 0.10, pixel * 1.25) * 0.9;
    c += starLayer(dir, 110.0, 0.12, pixel * 0.95) * 0.30;
    c += starLayer(dir, 260.0, 0.14, pixel * 0.85) * 0.09;
    return c * stars;
}

// Droga mleczna (milky - jasność względem gwiazd): pas wokół pochylonego koła wielkiego z ciemnymi smugami pyłu. Zmienia się
// łagodnie, więc może trafić do obrazu nieba w połowie rozdzielczości.
float3 milkyWay(float3 dir, float stars, float milky)
{
    float3 pole = normalize(float3(0.35, 0.80, -0.48));
    float band = exp(-pow(dot(dir, pole) * 3.4, 2.0));
    // Z dala od pasa droga mleczna jest ciemniejsza niż najmniejszy krok jasności ekranu - szumu 3D (najdroższa część
    // nieba, 10 oktaw) tam nie liczymy.
    if (band < 0.002) return float3(0.0, 0.0, 0.0);
    float clouds = fbm3(dir * 5.0 + 3.0, 5);
    float dust = smoothstep(0.42, 0.68, fbm3(dir * 8.5 + 11.0, 5));
    float3 color = lerp(float3(0.42, 0.46, 0.62), float3(0.75, 0.62, 0.52), clouds);
    return color * band * (0.012 + 0.10 * clouds * clouds) * (1.0 - 0.75 * dust) * milky * stars;
}

// Całe niebo nocne w jednym przebiegu: gwiazdy i droga mleczna.
float3 nightSky(float3 dir, float pixel, float stars, float milky)
{
    return starField(dir, pixel, stars) + milkyWay(dir, stars, milky);
}

// Tarcza słońca z miękkim brzegiem i poświatą; angularRadius - promień kątowy tarczy [rad]. Mnożnik barwy po stronie
// wywołującego (np. przepuszczalność atmosfery - czerwone słońce przy horyzoncie).
float3 sunDisc(float3 dir, float3 sunDir, float angularRadius)
{
    float ang = acos(clamp(dot(dir, sunDir), -1.0, 1.0));
    float disc = 1.0 - smoothstep(angularRadius * 0.92, angularRadius * 1.05, ang);
    float glow = 0.55 * exp(-ang / (angularRadius * 1.6)) + 0.16 * exp(-ang * 7.0);
    // Tarcza jest ok. 10 razy jaśniejsza od bieli: na ekranie SDR i tak obcięta do bieli (wygląd bez zmian), a na
    // ekranie HDR świeci naprawdę - to jedno z niewielu miejsc sceny jaśniejszych od bieli papieru.
    return disc * float3(10.0, 9.4, 8.1) + glow * float3(1.0, 0.85, 0.6);
}
