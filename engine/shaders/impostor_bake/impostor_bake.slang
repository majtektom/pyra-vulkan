// Wypiekanie impostora (object/impostor.h): model rysowany rzutem prostokątnym (ortogonalnym) z jednego kierunku
// do jednej klatki atlasu. Dwa wyjścia: kolor powierzchni (albedo, alfa = pokrycie) i normalna zapisana w układzie
// klatki - x w prawo, y w górę, z do patrzącego. Taki układ odczyta potem zwykły shader G-Buffera jako mapę normalnych
// płaskiego prostokąta impostora (perturbNormal: styczna = kierunek rosnącego u, czyli "w prawo").

import shared.material.cutout;   // alfa liści poprawiona o poziom mipmapy (jak w G-Bufferze)

[[vk::binding(0, 0)]] Texture2D baseColorTexture;   // tekstura części modelu (push descriptor)
[[vk::binding(0, 0)]] SamplerState baseColorSampler;

struct BakePush
{
    float4 origin;      // środek klatki w układzie modelu
    float4 right;       // xyz - kierunek "w prawo" klatki, w - 1 / połowa szerokości
    float4 up;          // xyz - "w górę", w - 1 / połowa wysokości
    float4 toViewer;    // xyz - kierunek do patrzącego, w - 1 / połowa głębokości
    float4 colorFactor; // kolor materiału części
    float alphaCutoff;  // piksele o mniejszej alfie są odrzucane (jak w G-Bufferze)
};
[[vk::push_constant]] ConstantBuffer<BakePush> push;

struct VertexInput
{
    [[vk::location(0)]] float3 position : POSITION;
    [[vk::location(1)]] float3 normal : NORMAL;
    [[vk::location(2)]] float3 color : COLOR;
    [[vk::location(3)]] float2 texCoord : TEXCOORD0;
};

struct VertexOutput
{
    float4 position : SV_Position;
    [[vk::location(0)]] float3 color : COLOR;
    [[vk::location(1)]] float2 texCoord : TEXCOORD0;
    [[vk::location(2)]] float3 frameNormal : TEXCOORD1;   // normalna w układzie klatki (prawo, góra, do patrzącego)
};

struct BakeOutput
{
    float4 albedo : SV_Target0;
    float4 normal : SV_Target1;
};

// Wypiekanie impostora: rzut prostokątny modelu na płaszczyznę jednego kierunku patrzenia (osie right/up klatki),
// normalna zapisana w układzie klatki - impostor odtworzy z niej oświetlenie.
VertexOutput vertexMain(VertexInput input)
{
    const float3 p = input.position - push.origin.xyz;
    VertexOutput output;
    // Rzut prostokątny: współrzędne ekranu wprost z odległości wzdłuż osi klatki. Y w Vulkanie rośnie w dół,
    // więc "góra" klatki to -y; bliżej patrzącego = mniejsza głębokość.
    output.position = float4(dot(p, push.right.xyz) * push.right.w, -dot(p, push.up.xyz) * push.up.w,
                             0.5 - 0.5 * dot(p, push.toViewer.xyz) * push.toViewer.w, 1.0);
    output.color = input.color;
    output.texCoord = input.texCoord;
    output.frameNormal = float3(dot(input.normal, push.right.xyz), dot(input.normal, push.up.xyz), dot(input.normal, push.toViewer.xyz));
    return output;
}

// Kolor (alpha-test jak liście w grze) i normalna klatki do dwóch tekstur atlasu.
BakeOutput fragmentMain(VertexOutput input, bool frontFace : SV_IsFrontFace)
{
    const float4 base = baseColorTexture.Sample(baseColorSampler, input.texCoord) * float4(input.color, 1.0) * push.colorFactor;
    if (cutoutAlpha(baseColorTexture, baseColorSampler, input.texCoord, base.a) < push.alphaCutoff) discard;
    // Liście są dwustronne: tylna strona trójkąta ma normalną odwróconą - dokładnie jak w shadeGBuffer. Nie "zawsze do
    // patrzącego": korony miewają normalne ustawione od środka drzewa, a liść z normalną od nas ma zostać ciemny.
    const float3 n = normalize(input.frameNormal) * (frontFace ? 1.0 : -1.0);
    BakeOutput output;
    output.albedo = float4(base.rgb, 1.0);
    output.normal = float4(n * 0.5 + 0.5, 1.0);
    return output;
}
