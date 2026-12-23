// =====================================================================================
// Łaty fal oceanu w świecie - wspólne dla tafli (ocean.slang) i pomiaru fali nad kamerą (ocean_probe.slang).
// =====================================================================================

static const uint kCascadeCount = 3u;
static const float kCascadeResolution = 256.0;   // próbek na bok łaty (OceanWaves::kResolution)

// Kierunek osi X łaty każdej kaskady w świecie (cos, sin kąta) - te same kąty co kCascadeRotationDegrees
// (ocean_spectrum.h): 17, 47 i 77 stopni. Różnie obrócone łaty nie powtarzają się wspólnymi rzędami.
static const float2 kCascadeAxis[3] = { float2(0.956305, 0.292372), float2(0.681998, 0.731354), float2(0.224951, 0.974370) };

// Punkt świata (x, z) w układzie łaty kaskady c.
float2 toPatch(float2 world, uint c)
{
    const float2 axis = kCascadeAxis[c];
    return float2(dot(world, axis), dot(world, float2(-axis.y, axis.x)));
}

// Wektor z układu łaty (przesunięcie, nachylenie) z powrotem w osiach świata.
float2 toWorld(float2 patchVector, uint c)
{
    const float2 axis = kCascadeAxis[c];
    return patchVector.x * axis + patchVector.y * float2(-axis.y, axis.x);
}
