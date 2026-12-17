// =====================================================================================
// Światła klatki (set 0): tablica wszystkich świateł i listy świateł lokalnych na klaster widoku.
// Pętla po światłach w shaderze idzie przez lightsAt / lightsInCluster + lightIndexIn (shared/lighting/light_clusters.slang),
// nie wprost po tablicy.
// =====================================================================================

import shared.lighting.light_types;

// Wszystkie światła sceny (do kRendererMaxLights), najpierw kierunkowe (directionalLightCount w UBO), potem lokalne.
// Osobny bufor na klatkę - zapisuje go CPU w updateUniformBuffer (renderer_core.cpp).
[[vk::binding(6, 0)]] StructuredBuffer<LightData> sceneLights;
// Listy świateł lokalnych na klaster widoku (shared/lighting/light_clusters.slang) - liczy je compute
// lighting/light_cluster_build.slang na początku klatki.
[[vk::binding(7, 0)]] StructuredBuffer<uint> lightClusters;
