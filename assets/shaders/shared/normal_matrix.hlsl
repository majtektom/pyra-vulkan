#ifndef NORMAL_MATRIX_HLSL
#define NORMAL_MATRIX_HLSL

// Macierz normalnych: odwrotność transponowanej części 3x3 macierzy modelu, (A^-1)^T.
//
// Dlaczego nie sama macierz modelu? Normalna ma być prostopadła do powierzchni. Przy skali RÓŻNEJ w osiach
// (np. skrzynia rozciągnięta 4 razy w X) przekształcenie A pochyla powierzchnię inaczej niż wektor - normalna
// pomnożona przez A przestaje być prostopadła i oświetlenie jest krzywe. Warunek prostopadłości n . t = 0
// (t - wektor styczny, przechodzi przez A) zostaje zachowany dla n' = (A^-1)^T n.
//
// Wzór bez liczenia odwrotności wprost: dla A o wierszach r0, r1, r2 kolumny A^-1 to
// cross(r1, r2), cross(r2, r0), cross(r0, r1) podzielone przez wyznacznik det = dot(r0, cross(r1, r2)).
// Po transpozycji te iloczyny wektorowe są WIERSZAMI wyniku. Dzielimy przez det (a nie tylko normalizujemy),
// bo przy odbiciu lustrzanym (det < 0) inaczej normalna wskazywałaby do środka bryły.
// Przy samym obrocie i skali równej wynik jest równoległy do A - po normalize() to samo co dawniej.
//
// Indeks m[i] w HLSL to zawsze i-ty WIERSZ (niezależnie od column_major - to tylko układ w pamięci),
// a mnożymy mul(macierz, wektor) - tak samo jak pozycję mul(model, float4(p, 1)).
float3x3 normalMatrix(float4x4 m)
{
    const float3 r0 = m[0].xyz, r1 = m[1].xyz, r2 = m[2].xyz;
    const float3 c0 = cross(r1, r2), c1 = cross(r2, r0), c2 = cross(r0, r1);
    const float det = dot(r0, c0);
    // Macierz zdegenerowana (skala 0 w którejś osi) - nie dzielimy przez zero; normalna i tak nie ma sensu.
    const float inv = abs(det) > 1e-12 ? 1.0 / det : 1.0;
    return float3x3(c0 * inv, c1 * inv, c2 * inv);
}

#endif
