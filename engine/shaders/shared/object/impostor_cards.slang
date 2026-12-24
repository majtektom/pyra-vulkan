// Wybór prostokąta impostora (object/impostor.h). Każdy z 13 prostokątów ma obraz CAŁEGO drzewa z jednego kierunku:
// 6 z boku co 60 stopni, 6 pochylonych o 45 stopni i jeden z góry. Narysowane wszystkie naraz sumowałyby korony
// (drzewo 2-3 razy gęstsze, kilka pni), dlatego widać tylko ten, którego kierunek leży najbliżej kierunku do patrzącego.
// "Patrzący" to kamera, światło (mapa cieni) albo początek promienia (RT) - każdy wybiera prostokąt dla siebie.

import shared.object.lod_dither;

// Odstępy kierunków wypiekania - te same co kViewsAround i kTiltedElevation w engine/object/impostor.cpp.
static const float kImpostorAzimuthStep = 3.14159265 / 3.0;
static const float kImpostorElevationStep = 3.14159265 / 4.0;
// Szerokość strefy (w ułamku odstępu), w której sąsiednie prostokąty przechodzą w siebie ditheringiem.
static const float kImpostorBlend = 0.25;

// O ile odstępów kierunek do patrzącego odbiega od kierunku prostokąta: x - w poziomie, y - w pionie. Prostokąt jest
// właściwy, gdy obie liczby leżą w [-0,5; 0,5). Oba wektory w tym samym układzie (świata albo obiektu), y do góry.
float2 impostorCardOffset(float3 cardNormal, float3 toViewer)
{
    const float3 n = normalize(cardNormal);
    const float3 v = normalize(toViewer);
    // Patrzenie od dołu - jak z poziomu: takich klatek nie ma.
    const float elevation = asin(clamp(v.y, 0.0, 1.0)) - asin(clamp(n.y, 0.0, 1.0));
    float azimuth = 0.0;
    if (n.y < 0.99)   // widok z góry jest jeden dla wszystkich kierunków poziomych
        azimuth = atan2(n.z * v.x - n.x * v.z, n.x * v.x + n.z * v.z);
    return float2(azimuth / kImpostorAzimuthStep, elevation / kImpostorElevationStep);
}

// Czy patrzący widzi ten prostokąt. shift przesuwa granice wyboru - dla wszystkich prostokątów tak samo, więc przy
// każdym przesunięciu wybrany jest dokładnie jeden. Zero: bez przejść (mapa cieni, promienie).
bool impostorCardChosen(float2 offset, float2 shift)
{
    const float2 o = offset + shift;
    return all(o >= -0.5) && all(o < 0.5);
}

// Czy prostokąt może się pojawić w którymkolwiek pikselu (granica z zapasem na dithering). Shader wierzchołków
// odrzuca pozostałe w całości, zanim karta zacznie wypełniać ich piksele.
bool impostorCardPossible(float2 offset)
{
    return all(abs(offset) <= 0.5 + 0.5 * kImpostorBlend);
}

// Czy piksel w strefie przejścia należy do sąsiedniego prostokąta (wtedy trzeba go odrzucić). pixel = SV_Position.xy.
// Szum z zamienionymi osiami - inny niż w przejściu LOD, żeby oba wzory się nie zgrywały. Tylko odpowiedź, bez `discard` -
// shader odrzuca piksel raz, ze wszystkich powodów naraz (dlaczego - shared/object/lod_fade.slang).
bool impostorCardHides(float2 pixel, float2 offset)
{
    const float2 noise = float2(lodDitherNoise(pixel.yx), lodDitherNoise(pixel.yx * float2(1.0, 3.0) + 11.0));
    return !impostorCardChosen(offset, (noise - 0.5) * kImpostorBlend);
}
