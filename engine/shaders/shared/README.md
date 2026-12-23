# Wspólne moduły shaderów (`engine/shaders/shared/`)

Moduły Slanga importowane przez shadery: `import shared.<katalog>.<moduł>;` (kropka = katalog, np.
`import shared.lighting.surface_lighting;`). Import nie przechodzi dalej - shader importuje każdy moduł, z którego
sam coś bierze. Każda rzecz ma jedno miejsce - nie kopiować funkcji ani deklaracji do shaderów.

| Katalog | Przeznaczenie | Moduły |
|---|---|---|
| `frame/` | zasoby klatki (set 0) | `globals` (UBO klatki), `bindless` (`textures[]`), `shadow_map`, `environment_map`, `instance_data`, `scene_lights`, `debug_views` (`kDebug*`) |
| `object/` | rysowanie obiektu: push constants, instancje, LOD, teselacja | `object_push`, `shadow_push`, `instancing`, `lod_fade`, `lod_dither`, `impostor_cards`, `displacement`, `terrain_height` |
| `material/` | materiał i opis powierzchni | `material_data` (bufor materiałów), `material_sampling`, `surface` (`SurfaceData`), `gbuffer_output` (`packGBuffer`), `glass`, `cutout` |
| `lighting/` | oświetlenie powierzchni | `surface_lighting` (`shadeSurface`, `applyAtmosphere`), `light_types`, `light_eval`, `light_clusters`, `pbr`, `layer_brdf`, `environment_lighting`, `surface_debug`, `fog_of_war` |
| `shadows/` | cienie z map cieni | `shadow_pcf` (kaskady, zanikanie), `shadow_projection` (bias, rzut), `shadow_filter` (PCF), `sun_shadow` |
| `raytracing/` | wyniki śledzenia promieni czytane przez oświetlenie | `rt_lighting`, `rt_shadow_encoding` (format maski cieni RT) |
| `sky/` | niebo i atmosfera | `atmosphere_scatter`, `night_sky` |
| `math/` | matematyka bez zasobów | `noise`, `normal_matrix`, `sh9` (harmoniki sferyczne), `cube_map` |
| `post/` | efekty na gotowym obrazie | `fxaa` |

Moduły tylko jednej grupy shaderów leżą przy nich jako `*_common.slang` (np. `rt/rt_common.slang`,
`gbuffer/gbuffer_common.slang`). CMake (`cmake/ShaderBundles.cmake`) śledzi `shared/*/*.slang` i `*/*_common.slang` -
zmiana takiego pliku przebudowuje shadery; moduł o innej nazwie poza `shared/` nie byłby śledzony.
