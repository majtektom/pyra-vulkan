// Szum ditheringu przejść między poziomami LOD (lod_fade.slang) i między prostokątami impostora (impostor_cards.slang).

// Szum przeplatanego gradientu (Jimenez, "interleaved gradient noise"): wartość 0..1 dla piksela, sąsiednie
// piksele mają bardzo różne wartości - wzór ditheringu jest drobny i równomierny.
float lodDitherNoise(float2 pixel)
{
    return frac(52.9829189 * frac(dot(floor(pixel), float2(0.06711056, 0.00583715))));
}
