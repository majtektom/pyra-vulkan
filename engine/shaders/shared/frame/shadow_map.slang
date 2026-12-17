// =====================================================================================
// Tablica map cieni klatki (set 0 binding 2): warstwy kaskad słońca + atlas 2x2 świateł lokalnych, z samplerem
// porównującym. Dla shaderów forward (przezroczyste, woda); przebieg deferred ma tę samą mapę we własnym zestawie
// (set 1) i przekazuje ją do shadeSurface(). Próbkowanie: shared/shadows/shadow_pcf.slang.
// =====================================================================================

[[vk::binding(2, 0)]] Texture2DArray<float> globalShadowMap;
[[vk::binding(2, 0)]] SamplerComparisonState globalShadowSampler;
