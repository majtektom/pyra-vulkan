import shared.object.shadow_push;   // blok push constants (układ jak w push_constants.h)

struct VertexInput
{
    [[vk::location(0)]] float3 position : POSITION;
    [[vk::location(3)]] float2 texCoord : TEXCOORD0;
};

struct VertexOutput
{
    float4 position : SV_Position;
    [[vk::location(0)]] float2 texCoord : TEXCOORD0;
};

import shared.frame.globals;   // UBO klatki, tablica tekstur bindless i jej sampler (wspólne dla wszystkich shaderów)
import shared.object.instancing;   // objectModel - macierz z push constants albo z bufora instancji
import shared.frame.bindless;

/**
 * @brief Shader wierzchołków dla generowania mapy cieni (Shadow Pass VS).
 * 
 * Transformuje wierzchołki ze współrzędnych lokalnych obiektu bezpośrednio 
 * do przestrzeni rzutowania światła (Light Space).
 */
VertexOutput vertexMain(VertexInput input, uint instanceId : SV_InstanceID)
{
    VertexOutput output;
    float4 worldPos = mul(objectModel(instanceId), float4(input.position, 1.0));
    output.position = mul(push.lightViewProj, worldPos);
    output.texCoord = input.texCoord;
    return output;
}

/**
 * @brief Shader pikseli dla generowania mapy cieni (Shadow Pass PS).
 * 
 * Normalnie, generowanie mapy głębokości (Depth Pass) nie wymaga shadera pikseli, 
 * ponieważ sprzęt automatycznie zapisuje wartość Z bufora. 
 * Jednak dla materiałów z maską przezroczystości (np. liście drzew, trawy, siatka płotu), 
 * musimy odczytać kanał alfa tekstury i odrzucić przezroczyste piksele (discard). 
 * W przeciwnym razie cień liści byłby litym, brzydkim kwadratem!
 */
void fragmentMain(VertexOutput input)
{
    if (push.alphaCutoff > 0.0)
    {
        // Pobranie wartości alfa z tekstury
        float alpha = textures[push.baseColorTextureSet].Sample(globalSampler, input.texCoord).a;
        
        // Odrzucenie piksela (brak zapisu głębokości do mapy cieni), jeśli jest przezroczysty
        if (alpha < push.alphaCutoff)
            discard;
    }
}
