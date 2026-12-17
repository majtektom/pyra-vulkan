// Macierz świata obiektu dla shaderów wierzchołków G-Buffera i map cieni. Renderer łączy kolejne paczki z tą samą
// siatką i tym samym materiałem w jedno rysowanie z wieloma instancjami: wtedy useInstances != 0, a macierz każdej
// kopii leży w buforze instancji klatki (globals.slang, binding 3) pod indeksem instanceBase + SV_InstanceID.
// Pojedyncza paczka - jak dawniej, macierz z push constants (pole model).
// Rysowanie zawsze z firstInstance = 0 - SV_InstanceID liczy się wtedy od zera niezależnie od tego, jak kompilator tłumaczy SV_InstanceID.

import shared.frame.globals;
import shared.frame.instance_data;

// Pola push constants potrzebne do instancingu. Bloki push constants są różne (obiekt - shared/object/object_push.slang,
// mapa cieni - shared/object/shadow_push.slang), więc ten moduł tylko deklaruje funkcje (extern), a moduł bloku
// dostarcza je (export) ze swoich pól. Osobna funkcja na każde pole: po wklejeniu treści (łączenie programu)
// pole jest czytane dopiero w gałęzi, która go potrzebuje - jak przy bezpośrednim odczycie push constants.
extern float4x4 drawModel();       // macierz pojedynczej paczki
extern uint drawInstanceBase();    // pierwsza macierz serii w buforze instancji
extern uint drawUseInstances();    // != 0: seria instancji

// Macierz świata obiektu nr instanceId w rysowaniu. Zwykłe if, nie "warunek ? a : b": przy wartościach z funkcji
// kompilator liczy wtedy obie strony (select), czyli czytałby bufor instancji także dla pojedynczej paczki.
float4x4 objectModel(uint instanceId)
{
    if (drawUseInstances() != 0u)
        return instanceData[drawInstanceBase() + instanceId].model;
    return drawModel();
}
