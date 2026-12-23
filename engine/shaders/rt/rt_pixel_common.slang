// Piksel G-Buffera, z którego wychodzą promienie przebiegów compute RT (cienie, oświetlenie, odbicia): normalna,
// głębokość i pozycja świata. Osobno od rt_common.slang, bo tego modułu potrzebują tylko przebiegi na G-Bufferze.
import shared.material.gbuffer_output;   // gbufferWorldPosition
import rt.rt_push_common;                // rozmiar ekranu (rt.*)

[[vk::binding(2, 1)]] Texture2D<float4> gbufferNormalIn;   // normalna (rgb, 0..1) + chropowatość
[[vk::binding(3, 1)]] Texture2D<float2> gbufferDepthIn;    // x - głębokość w układzie kamery (0 - tło)

// Pozycja świata piksela p G-Buffera (pełna rozdzielczość).
float3 pixelWorldPosition(uint2 p, float depth)
{
    return gbufferWorldPosition((float2(p) + 0.5) / float2(rt.fullWidth, rt.fullHeight), depth);
}
