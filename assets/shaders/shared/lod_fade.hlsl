#ifndef SHARED_LOD_FADE_HLSL
#define SHARED_LOD_FADE_HLSL

// Płynne przejście między poziomami szczegółów (LOD) przez dithering. W strefie przejścia renderer rysuje oba
// poziomy obiektu: ten, który się pojawia, z lodFade = t (rysuje ułamek t pikseli), i ten, który znika,
// z lodFade = -t (rysuje dokładnie pozostałe piksele). Oba używają tego samego szumu piksela ekranu, więc każdy
// piksel ma dokładnie jeden z poziomów - bez dziur i bez podwójnego rysowania. Gdy kamera się zbliża lub oddala,
// t zmienia się płynnie i stara siatka "rozpuszcza się" w nowej zamiast przeskoku.
// Wymaga bloku push constants materiału (shared/material_push.hlsl - pola lodFade, useInstances, instanceBase)
// i globals.hlsl (bufor instancji).

// Szum przeplatanego gradientu (Jimenez, "interleaved gradient noise"): wartość 0..1 dla piksela, sąsiednie
// piksele mają bardzo różne wartości - wzór ditheringu jest drobny i równomierny.
float lodDitherNoise(float2 pixel)
{
    return frac(52.9829189 * frac(dot(floor(pixel), float2(0.06711056, 0.00583715))));
}

// lodFade obiektu (wołać w shaderze wierzchołków): w serii instancji każdy obiekt ma własny - z bufora instancji,
// pojedyncza paczka - z push constants. Do piksela przekazać jako nointerpolation (stała dla trójkąta).
float objectLodFade(uint instanceId)
{
    return useInstances != 0u ? instanceData[instanceBase + instanceId].extra.x : lodFade;
}

// Odrzuca piksel, który w tej chwili przejścia należy do drugiego poziomu. pixel = SV_Position.xy,
// fade - objectLodFade z shadera wierzchołków.
void applyLodFade(float2 pixel, float fade)
{
    if (fade == 0.0)
        return;
    const float n = lodDitherNoise(pixel);
    if (fade > 0.0 ? n >= fade : n < -fade)
        discard;
}

#endif
