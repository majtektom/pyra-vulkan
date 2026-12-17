// =====================================================================================
// Mapa otoczenia do odbić (IBL, set 0 binding 4): niebo przechwycone co kilka klatek do sześcianu i rozmyte -
// poziom mip = chropowatość (renderer_ibl.cpp, ibl/ibl_prefilter.slang). Czyta ją environmentSpecular
// (shared/lighting/environment_lighting.slang), gdy iblEnabled w UBO klatki.
// =====================================================================================

[[vk::binding(4, 0)]] TextureCube<float4> environmentMap;
[[vk::binding(4, 0)]] SamplerState environmentSampler;
