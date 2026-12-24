// Płynne przejście między poziomami szczegółów (LOD) przez dithering. W strefie przejścia renderer rysuje oba
// poziomy obiektu: ten, który się pojawia, z lodFade = t (rysuje ułamek t pikseli), i ten, który znika,
// z lodFade = -t (rysuje dokładnie pozostałe piksele). Oba używają tego samego szumu piksela ekranu, więc każdy
// piksel ma dokładnie jeden z poziomów - bez dziur i bez podwójnego rysowania. Gdy kamera się zbliża lub oddala,
// t zmienia się płynnie i stara siatka "rozpuszcza się" w nowej zamiast przeskoku.
// Pola lodFade, useInstances, instanceBase - z push constants obiektu (shared/object/object_push.slang), bufor instancji -
// z globals.slang.

import shared.frame.globals;
import shared.object.object_push;
import shared.frame.instance_data;
import shared.object.lod_dither;

// lodFade obiektu (wołać w shaderze wierzchołków): w serii instancji każdy obiekt ma własny - z bufora instancji,
// pojedyncza paczka - z push constants. Do piksela przekazać jako nointerpolation (stała dla trójkąta).
float objectLodFade(uint instanceId)
{
    return push.useInstances != 0u ? instanceData[push.instanceBase + instanceId].extra.x : push.lodFade;
}

// Czy piksel należy w tej chwili przejścia do drugiego poziomu (wtedy trzeba go odrzucić). pixel = SV_Position.xy,
// fade - objectLodFade z shadera wierzchołków. Tylko odpowiedź, bez `discard`: shader ma odrzucać RAZ, razem z progiem
// alfy (shadeGBuffer, shadeImpostor). Osobny `discard` na początku shadera, a po nim drugi od alfy, zawieszał kartę
// Intel UHD (Gen9, Mesa 26.2) - "GPU HANG" w G-Bufferze przy widoku lasu z bliska.
bool lodFadeHides(float2 pixel, float fade)
{
    if (fade == 0.0)
        return false;
    const float n = lodDitherNoise(pixel);
    return fade > 0.0 ? n >= fade : n < -fade;
}
