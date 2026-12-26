// =====================================================================================
// Fale oceanu metodą Tessendorfa (OceanWaves, object/ocean_waves.cpp): widmo fal -> odwrotna FFT -> mapy.
//
// Morze jest sumą ok. 65 tys. fal na każdą z 3 warstw ("kaskad") - każda
// warstwa to kwadratowa łata L x L metrów, powtarzana na całym oceanie. Długie fale (setki metrów) są w kaskadzie 0,
// średnie w 1, krótkie (do ~20 cm) w 2 - razem nie widać powtórzeń.
//
// Co klatkę, dla każdej kaskady (dwa przebiegi - mniej barier i bez zapisu widma do pamięci osobnym krokiem):
//  1. mainFftRows: dla każdej fali (wektor falowy k) amplituda h0(k) z CPU (widmo JONSWAP z losowymi fazami)
//     obraca się w czasie z prędkością omega = sqrt(g |k|) - fale długie biegną szybciej. Z niej 8 widm: wysokość,
//     przesunięcia poziome (ostre grzbiety, płaskie doliny), nachylenia i ich pochodne (ściśnięcie tafli -> piana).
//     Od razu odwrotna FFT (radix-4) wzdłuż wierszy (oś X), wynik do bufora roboczego.
//  2. mainFftColumns: odwrotna FFT kolumn (oś Z) - z widm robią się wartości w punktach łaty - i zapis do obrazów
//     RGBA16F: przesunięcie (x, wysokość, z, piana) i nachylenie.
// Ocean (ocean.slang) czyta te obrazy z mipmapami - dalekie fale same się uśredniają.
// =====================================================================================

static const uint kSize = 256u;        // rozmiar łaty w próbkach (= OceanWaves::kResolution)
static const uint kLog2Size = 8u;
static const uint kThreads = kSize / 4u;   // wątków w grupie - każdy liczy cztery próbki linii
static const uint kCascades = 3u;
static const float kGravity = 9.81;
static const float kTwoPi = 6.283185307;

struct OceanFftPush
{
    float4 cascadeLength;   // xyz = bok łaty kaskady [m]
    float time;             // czas fal [s] (zawinięty na CPU do okresu powtarzania; waveSpeed już w nim jest)
    float repeatPeriod;     // okres powtarzania animacji [s] - pulsacje są jego wielokrotnościami (brak skoku przy zawinięciu)
    float choppiness;       // siła przesunięć poziomych (ostrość grzbietów), dobrana na CPU do stromości morza
    float deltaTime;        // czas od poprzedniej klatki [s] (zanikanie piany)
    uint firstFrame;        // 1 - obrazy jeszcze bez danych (piana nie bierze poprzedniej wartości)
    uint pad0, pad1, pad2;
};
[[vk::push_constant]] ConstantBuffer<OceanFftPush> push;

// Amplitudy startowe: na każdą kaskadę kSize x kSize wpisów (h0(k), sprzężone h0(-k)) - liczone na CPU z wiatru.
[[vk::binding(0, 0)]] StructuredBuffer<float4> initialSpectrum;
// Widma po FFT wierszy: wpis (kaskada c, pole f) zaczyna się od (c * 2 + f) * kSize^2.
// Pole 0: (Dx + i Y, Dz + i dDx/dz), pole 1: (dY/dx + i dY/dz, dDx/dx + i dDz/dz) - po dwie liczby zespolone
// (każda para to dwie wielkości rzeczywiste upakowane jako część rzeczywista i urojona; FFT liczy obie naraz).
[[vk::binding(1, 0)]] RWStructuredBuffer<float4> spectrum;
// Wyniki: przesunięcie (x, wysokość, z, piana) i nachylenie (dY/dx, dY/dz, ściśnięcie x, ściśnięcie z) kaskad.
[[vk::binding(2, 0)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> displacement0;
[[vk::binding(3, 0)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> displacement1;
[[vk::binding(4, 0)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> displacement2;
[[vk::binding(5, 0)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> slope0;
[[vk::binding(6, 0)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> slope1;
[[vk::binding(7, 0)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> slope2;

// Mnożenie liczb zespolonych (x = część rzeczywista, y = urojona).
float2 complexMul(float2 a, float2 b)
{
    return float2(a.x * b.x - a.y * b.y, a.x * b.y + a.y * b.x);
}

// Mnożenie przez i (obrót o 90 stopni) - pochodna fali e^(ikx) to i k e^(ikx).
float2 timesI(float2 a)
{
    return float2(-a.y, a.x);
}

// Wektor falowy próbki (x, y) kaskady c: numer wiersza/kolumny 0..N-1 to częstotliwości 0..N/2-1, potem ujemne
// (kolejność, w jakiej FFT oddaje i przyjmuje widmo).
float2 waveVector(uint2 texel, uint cascade)
{
    const int2 m = int2(texel) - int2(texel >= kSize / 2u) * int(kSize);
    return float2(m) * (kTwoPi / push.cascadeLength[cascade]);
}

// Widmo w chwili t, próbka texel kaskady: h(k, t) = h0(k) e^(i w t) + sprz(h0(-k)) e^(-i w t) (fala biegnąca
// w stronę k i jej para - razem dają rzeczywistą wysokość). Z wysokości wszystkie pozostałe pola przez mnożenie
// przez k (pochodna fali e^(ikx) to i k e^(ikx)). Wynik: dwa "pola" po dwie liczby zespolone.
void spectrumAt(uint2 texel, uint cascade, out float4 fieldA, out float4 fieldB)
{
    const float2 k = waveVector(texel, cascade);
    const float kLength = max(length(k), 0.00001);

    // Pulsacja zaokrąglona do wielokrotności 2pi / okres - animacja powtarza się co repeatPeriod sekund, więc czas
    // zawinięty na CPU nie rośnie bez końca (float traciłby dokładność po kilku godzinach gry).
    const float basePulse = kTwoPi / push.repeatPeriod;
    const float omega = round(sqrt(kGravity * kLength) / basePulse) * basePulse;
    const float phase = omega * push.time;
    const float2 rotation = float2(cos(phase), sin(phase));

    const float4 h0 = initialSpectrum[cascade * kSize * kSize + texel.y * kSize + texel.x];
    const float2 h = complexMul(h0.xy, rotation) + complexMul(h0.zw, float2(rotation.x, -rotation.y));

    // Przesunięcie poziome D = -i k/|k| h (punkty tafli zbiegają się do grzbietów - grzbiet ostry, dolina płaska).
    const float2 dx = timesI(h) * (-k.x / kLength);
    const float2 dz = timesI(h) * (-k.y / kLength);
    // Nachylenie wysokości: dY/dx = i kx h.
    const float2 dyDx = timesI(h) * k.x;
    const float2 dyDz = timesI(h) * k.y;
    // Pochodne przesunięć (jak bardzo tafla się ściska): dDx/dx = kx^2/|k| h, dDz/dz = kz^2/|k| h, dDx/dz = kx kz/|k| h.
    const float2 dxDx = h * (k.x * k.x / kLength);
    const float2 dzDz = h * (k.y * k.y / kLength);
    const float2 dxDz = h * (k.x * k.y / kLength);

    // Dwie rzeczywiste wielkości w jednej zespolonej: A + i B (po FFT A wraca w części rzeczywistej, B w urojonej).
    fieldA = float4(dx + timesI(h), dz + timesI(dxDz));
    fieldB = float4(dyDx + timesI(dyDz), dxDx + timesI(dzDz));
}

// Jedna linia obu pól w pamięci współdzielonej grupy - FFT liczy się na niej w miejscu.
groupshared float4 gFieldA[kSize];
groupshared float4 gFieldB[kSize];

// Miejsce próbki i po odwróceniu kolejności bitów - wtedy kolejne etapy FFT łączą sąsiednie, coraz dłuższe odcinki.
uint bitReversed(uint i)
{
    return reversebits(i) >> (32u - kLog2Size);
}

// Mnożenie obu liczb zespolonych pary przez w oraz przez i.
float4 mulPair(float4 a, float2 w) { return float4(complexMul(a.xy, w), complexMul(a.zw, w)); }
float4 timesIPair(float4 a) { return float4(-a.y, a.x, -a.w, a.z); }

// Dwa kolejne etapy FFT na czterech próbkach (x1, x3 już pomnożone przez w1): najpierw pary (0,1) i (2,3), potem (0,2) i (1,3).
// Mnożnik drugiej z tych par jest obrócony o 90 stopni, czyli to samo w razy i.
void butterfly4(inout float4 x0, inout float4 x1, inout float4 x2, inout float4 x3, float2 w1, float2 w)
{
    const float4 t1 = mulPair(x1, w1);
    const float4 t3 = mulPair(x3, w1);
    const float4 b0 = x0 + t1;
    const float4 b1 = x0 - t1;
    const float4 b2 = mulPair(x2 + t3, w);
    const float4 b3 = timesIPair(mulPair(x2 - t3, w));
    x0 = b0 + b2;
    x1 = b1 + b3;
    x2 = b0 - b2;
    x3 = b1 - b3;
}

// Odwrotna FFT linii w pamięci współdzielonej (wątek = cztery próbki na krok, oba pola naraz). Każdy float4 to dwie liczby
// zespolone. Bez dzielenia przez N - fale to po prostu suma h(k) e^(ikx), tak jak w widmie z CPU.
// Dwa etapy naraz (radix-4): 256 próbek to 4 kroki zamiast 8, więc dwa razy mniej barier i odczytów pamięci grupy.
void inverseFftShared(uint thread)
{
    // Krok łączy cztery odcinki długości quarter w jeden długości 4 * quarter. Mnożniki e^(+2 pi i pos / długość) (znak "+" -
    // transformata odwrotna): w dla całego odcinka, w^2 dla jego połowy.
    [unroll] for (uint stage = 0u; stage < kLog2Size; stage += 2u)
    {
        const uint quarter = 1u << stage;
        const uint pos = thread & (quarter - 1u);
        const uint i0 = ((thread >> stage) << (stage + 2u)) + pos;
        const uint i1 = i0 + quarter;
        const uint i2 = i1 + quarter;
        const uint i3 = i2 + quarter;
        const float angle = kTwoPi * float(pos) / float(4u * quarter);
        const float2 w = float2(cos(angle), sin(angle));
        const float2 w1 = float2(w.x * w.x - w.y * w.y, 2.0 * w.x * w.y);
        float4 a0 = gFieldA[i0], a1 = gFieldA[i1], a2 = gFieldA[i2], a3 = gFieldA[i3];
        float4 b0 = gFieldB[i0], b1 = gFieldB[i1], b2 = gFieldB[i2], b3 = gFieldB[i3];
        butterfly4(a0, a1, a2, a3, w1, w);
        butterfly4(b0, b1, b2, b3, w1, w);
        gFieldA[i0] = a0; gFieldA[i1] = a1; gFieldA[i2] = a2; gFieldA[i3] = a3;
        gFieldB[i0] = b0; gFieldB[i1] = b1; gFieldB[i2] = b2; gFieldB[i3] = b3;
        GroupMemoryBarrierWithGroupSync();
    }
}

// 1. Widmo w chwili t i FFT wiersza (oś X): grupa = jeden wiersz jednej kaskady (64 wątki, po 4 próbki).
[numthreads(kThreads, 1, 1)]
void mainFftRows(uint3 groupId : SV_GroupID, uint thread : SV_GroupIndex)
{
    const uint row = groupId.y;
    const uint cascade = groupId.z;
    [unroll] for (uint part = 0u; part < 4u; ++part)
    {
        const uint i = thread + part * kThreads;
        float4 fieldA, fieldB;
        spectrumAt(uint2(i, row), cascade, fieldA, fieldB);
        gFieldA[bitReversed(i)] = fieldA;
        gFieldB[bitReversed(i)] = fieldB;
    }
    GroupMemoryBarrierWithGroupSync();
    inverseFftShared(thread);

    const uint base = cascade * 2u * kSize * kSize + row * kSize;
    [unroll] for (uint part = 0u; part < 4u; ++part)
    {
        const uint i = thread + part * kThreads;
        spectrum[base + i] = gFieldA[i];
        spectrum[base + kSize * kSize + i] = gFieldB[i];
    }
}

// Zapis wyniku kaskady do jej obrazów (osobne zmienne - obrazów do zapisu nie da się indeksować liczbą z bufora).
void storeCascade(uint cascade, uint2 texel, float4 displacementValue, float4 slopeValue)
{
    if (cascade == 0u) { displacement0[texel] = displacementValue; slope0[texel] = slopeValue; }
    else if (cascade == 1u) { displacement1[texel] = displacementValue; slope1[texel] = slopeValue; }
    else { displacement2[texel] = displacementValue; slope2[texel] = slopeValue; }
}

// Poprzednia wartość piany kaskady (piana zanika powoli, a nie znika razem z grzbietem).
float previousFoam(uint cascade, uint2 texel)
{
    if (cascade == 0u) return displacement0[texel].w;
    if (cascade == 1u) return displacement1[texel].w;
    return displacement2[texel].w;
}

// Mapy dla shadera oceanu w punkcie łaty. a = (Dx, Y, Dz, dDx/dz), b = (dY/dx, dY/dz, dDx/dx, dDz/dz) - części
// rzeczywiste i urojone z FFT. Przesunięcie poziome z ostrością grzbietów (choppiness). Piana tam, gdzie tafla się
// ściska: J = wyznacznik pochodnych przesunięcia (1 - spokojna woda, < 0,5 - grzbiet się zawija i łamie).
void assemble(uint cascade, uint2 texel, float4 a, float4 b)
{
    const float lambda = push.choppiness;
    const float jxx = 1.0 - lambda * b.z;
    const float jzz = 1.0 - lambda * b.w;
    const float jxz = lambda * a.w;
    const float jacobian = jxx * jzz - jxz * jxz;

    // Nowa piana: od J = 1 (brak ściśnięcia) do J = 0 (zawinięcie) rośnie 0 -> 1; stara zanika ok. 1,5 s.
    const float fresh = saturate(1.0 - jacobian);
    float foam = fresh;
    if (push.firstFrame == 0u)
        foam = max(fresh, previousFoam(cascade, texel) * exp(-push.deltaTime * 0.7));

    // Przesunięcie: punkt tafli idzie o -lambda * D (do grzbietu); nachylenie zapisane z ściśnięciem
    // (shader liczy z nich normalną po przesunięciu: dY/dX = dY/dx / (1 - lambda dDx/dx)).
    storeCascade(cascade, texel, float4(-lambda * a.x, a.y, -lambda * a.z, foam),
                 float4(b.x, b.y, lambda * b.z, lambda * b.w));
}

// 2. FFT kolumny (oś Z) i zapis map: grupa = jedna kolumna jednej kaskady.
[numthreads(kThreads, 1, 1)]
void mainFftColumns(uint3 groupId : SV_GroupID, uint thread : SV_GroupIndex)
{
    const uint column = groupId.y;
    const uint cascade = groupId.z;
    const uint base = cascade * 2u * kSize * kSize + column;
    [unroll] for (uint part = 0u; part < 4u; ++part)
    {
        const uint i = thread + part * kThreads;
        gFieldA[bitReversed(i)] = spectrum[base + i * kSize];
        gFieldB[bitReversed(i)] = spectrum[base + kSize * kSize + i * kSize];
    }
    GroupMemoryBarrierWithGroupSync();
    inverseFftShared(thread);

    [unroll] for (uint part = 0u; part < 4u; ++part)
    {
        const uint i = thread + part * kThreads;
        assemble(cascade, uint2(column, i), gFieldA[i], gFieldB[i]);
    }
}
