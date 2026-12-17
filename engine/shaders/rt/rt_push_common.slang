// Parametry przebiegów RT (RtPush w renderer_impl.h) - jeden blok dla wszystkich kroków: promienie (rt_common.slang)
// i odszumianie oświetlenia (rt_gi_denoise.slang). Osobny plik, bo odszumianie nie potrzebuje TLAS ani G-Buffera.
struct RtPushData
{
    float4x4 prevViewProj;   // widok-rzut poprzedniej klatki (oświetlenie RT: reprojekcja)
    uint outWidth;           // rozmiar obrazu wyjścia (cienie - ekran, oświetlenie - połowa)
    uint outHeight;
    uint fullWidth;          // rozmiar ekranu
    uint fullHeight;
    uint frame;              // numer klatki (ziarno liczb losowych)
    uint filterStep;         // rozmycie à-trous: odstęp próbek (1, 2, 4)
    uint historyValid;       // 0 - pierwsza klatka / po zmianie rozmiaru: bez historii
    uint pad0;               // odbicia RT: 1 - ostatni przebieg rozmycia (wynik przemnożony przez wagę)
    float maxHistory;        // najwięcej klatek w średniej
    float hitSkyScale;       // jaka część światła nieba oświetla trafioną powierzchnię
    float rayLength;         // zasięg promieni (słońce, oświetlenie)
    float softShadows;       // cienie RT: 1 - miękkie (punkt na źródle światła), 0 - ostre (środek światła)
};
[[vk::push_constant]] ConstantBuffer<RtPushData> rt;
