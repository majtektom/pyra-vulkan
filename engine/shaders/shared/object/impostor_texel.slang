// Odczyt atlasu impostora bez filtrowania. Mipmapy atlasu są losowane, nie uśredniane (impostorMips w
// engine/object/impostor.cpp): piksel to jeden prawdziwy liść z jego kolorem i normalną. Zwykłe Sample zmieszałoby
// sąsiednie liście z tłem w plamę, więc bierzemy dokładnie jeden piksel z poziomu, na którym jest on nie większy niż piksel ekranu.

import shared.frame.bindless;

// Który piksel atlasu czytać: xy - położenie na poziomie z. Liczone raz i wspólne dla atlasu koloru i normalnych
// (mają ten sam rozmiar). Używa pochodnych ekranowych - wołać przed discard i poza gałęziami zależnymi od piksela.
int3 impostorTexel(uint textureSet, float2 uv)
{
    uint width, height, levels;
    textures[textureSet].GetDimensions(0u, width, height, levels);
    const float2 texel = uv * float2(width, height);
    const float footprint = max(length(ddx(texel)), length(ddy(texel)));   // ile pikseli atlasu mieści się w pikselu ekranu
    const int level = clamp(int(floor(log2(max(footprint, 1.0)))), 0, int(levels) - 1);
    const int2 size = max(int2(width, height) >> level, int2(1, 1));
    return int3(clamp(int2(uv * float2(size)), int2(0, 0), size - 1), level);
}
