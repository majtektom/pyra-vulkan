// =====================================================================================
// Odbicie od dodatkowych warstw materiału (glTF: iridescence, sheen) - wzory dla shadeSurface (surface_lighting.slang):
//   - thinFilmReflectance: opalizacja cienkiej warstwy (bańka mydlana, olej na wodzie),
//   - sheenDistribution / sheenVisibility: meszek tkaniny (aksamit).
// Lakier (clearcoat) nie ma tu osobnego wzoru - to zwykły płat GGX z pbr.slang z chropowatością lakieru.
// Parametry warstw wypełnia applyMaterialLayers (material_sampling.slang).
// =====================================================================================

import shared.lighting.pbr;   // PI

// Opalizacja: kolor odbicia od cienkiej przezroczystej warstwy (bańka mydlana, olej na wodzie). Fala odbita od
// górnej i od dolnej granicy warstwy nakłada się: przesunięcie = droga optyczna 2 * n * d * cos(kąta w warstwie)
// (+ pół fali przy odbiciu od gęstszego ośrodka). Dla każdej długości fali (R 650, G 532, B 450 nm) inne - stąd
// tęczowe pasy, które przesuwają się z kątem patrzenia. Wynik 0..1 na kanał.
float3 thinFilmReflectance(float NdotV, float thicknessNm)
{
    const float filmIor = 1.33;
    const float sinT2 = (1.0 - NdotV * NdotV) / (filmIor * filmIor);   // prawo Snella: kąt wewnątrz warstwy
    const float cosT = sqrt(max(1.0 - sinT2, 0.0));
    const float pathDifference = 2.0 * filmIor * thicknessNm * cosT;
    const float3 wavelengths = float3(650.0, 532.0, 450.0);
    return 0.5 + 0.5 * cos(6.2831853 * (pathDifference / wavelengths + 0.5));
}

// Meszek tkaniny (sheen): rozkład "Charlie" (Estevez, Kulla 2017) - włókna sterczące z tkaniny odbijają światło
// głównie przy krawędziach (N·H małe), odwrotnie niż połysk GGX. roughness 0..1 (glTF sheenRoughness).
float sheenDistribution(float NdotH, float roughness)
{
    const float alpha = max(roughness * roughness, 0.001);
    const float invAlpha = 1.0 / alpha;
    const float sin2 = max(1.0 - NdotH * NdotH, 0.0001);
    return (2.0 + invAlpha) * pow(sin2, invAlpha * 0.5) / (2.0 * PI);
}

// Widoczność meszku (Neubelt, Pettineo 2013) - prosta, bez zacieniania mikrowłókien.
float sheenVisibility(float NdotL, float NdotV)
{
    return 1.0 / max(4.0 * (NdotL + NdotV - NdotL * NdotV), 0.0001);
}
