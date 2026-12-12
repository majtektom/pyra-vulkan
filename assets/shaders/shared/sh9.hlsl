#ifndef SHARED_SH9_HLSL
#define SHARED_SH9_HLSL

// =====================================================================================
// Harmoniki sferyczne (SH - spherical harmonics) rzędu 2: 9 liczb opisuje, jak jasność zmienia się z kierunkiem.
//
// To "szereg Fouriera na kuli": współczynnik 0 to średnia jasność, 1-3 - jak bardzo jedna strona jest jaśniejsza od
// przeciwnej (niebo nad głową vs ziemia, strona słońca vs cień), 4-8 - wolniejsze wzory (jasny pas przy horyzoncie).
// Do światła rozproszonego (matowa powierzchnia zbiera światło z całej półkuli) więcej szczegółów nie trzeba -
// całkowanie po półkuli i tak je rozmywa. Dlatego 9 liczb RGB zastępuje całą mapę otoczenia.
//
// Projekcję liczy compute (mainSh w ibl/ibl_prefilter.hlsl), a oświetlenie (surface_lighting.hlsl) woła shEvaluate9
// dla normalnej powierzchni. Stałe to znormalizowane funkcje bazowe Y_lm z literatury (Ramamoorthi i Hanrahan 2001).
// =====================================================================================

// Wartości 9 funkcji bazowych w kierunku d (wektor jednostkowy). Ta sama kolejność w projekcji i w odczycie.
void shBasis9(float3 d, out float b[9])
{
    b[0] = 0.282095;
    b[1] = 0.488603 * d.y;
    b[2] = 0.488603 * d.z;
    b[3] = 0.488603 * d.x;
    b[4] = 1.092548 * d.x * d.y;
    b[5] = 1.092548 * d.y * d.z;
    b[6] = 0.315392 * (3.0 * d.z * d.z - 1.0);
    b[7] = 1.092548 * d.x * d.z;
    b[8] = 0.546274 * (d.x * d.x - d.y * d.y);
}

// Mnożnik pasma przy zamianie "jasność nieba" -> "światło zebrane przez matową powierzchnię" (splot z cos, podzielony
// przez pi): pasmo 0 - 1, pasmo 1 - 2/3, pasmo 2 - 1/4. Wyższe pasma słabną - dlatego wystarczają trzy.
float shCosineBand(uint index)
{
    return index == 0u ? 1.0 : (index < 4u ? 2.0 / 3.0 : 0.25);
}

#endif
