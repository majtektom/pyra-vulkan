// Alfa do progu wycinania (liście, kraty). Mipmapa uśrednia alfę: z daleka drobny liść i dziura obok dają np. 0,3 - poniżej
// progu 0,5, więc korona łysieje z odległością. Podnosimy alfę tym bardziej, im mniejszy poziom mipmapy czyta karta;
// pełne miejsca (alfa 1) i zupełnie puste (0) się nie zmieniają. Ta sama funkcja w G-Bufferze, w mapach cieni i przy
// wypiekaniu impostorów - inaczej cień i impostor miałyby inną gęstość niż drzewo.

// O ile rośnie alfa na jeden poziom mipmapy - dobrane tak, żeby korony miały gęstość jak bez mipmap.
static const float kCutoutAlphaPerMip = 0.12;

// alpha - wartość odczytana z tex w uv zwykłym Sample. Używa pochodnych ekranowych - wołać poza gałęziami zależnymi od piksela.
float cutoutAlpha(Texture2D tex, SamplerState samp, float2 uv, float alpha)
{
    return alpha * (1.0 + max(tex.CalculateLevelOfDetail(samp, uv), 0.0) * kCutoutAlphaPerMip);
}
