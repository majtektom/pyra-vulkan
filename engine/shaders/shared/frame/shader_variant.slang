// =====================================================================================
// Warianty shaderów (stałe specjalizacji): wartość podaje się przy tworzeniu potoku (GraphicsPipelineBuilder::fragmentConstant),
// a sterownik usuwa wtedy niepotrzebne gałęzie. Zwykły if od UBO nie wystarcza: kod rzadkich trybów dalej zajmuje rejestry karty,
// na Intelu tak bardzo, że shader oświetlenia zrzucał je do pamięci i liczył 8 pikseli naraz zamiast 16.
//
// Numery = kShaderConstant* w engine/render/pipeline_builder.h. Domyślnie true: potok, który nic nie poda, ma wszystko.
// =====================================================================================

// Rzadkie tryby oświetlenia: podglądy z panelu F6, śledzenie promieni, tryb bez oświetlenia. Deferred ma dwa potoki
// (renderer_deferred_pass.cpp) i bierze pełny tylko wtedy, gdy któryś z tych trybów działa.
[[vk::constant_id(0)]]
const bool kRareLightingModes = true;

// Gwiazdy i droga mleczna w shaderze nieba (SkydomeRenderer::skyPipeline - w dzień potok bez nich).
[[vk::constant_id(1)]]
const bool kNightSky = true;

// Przebieg końcowy (post/tonemap.slang, FinalPass): rzadkie tryby - podglądy z panelu F6 i ekran HDR.
[[vk::constant_id(2)]]
const bool kFinalRareModes = true;

// Przebieg końcowy bez rzadkich trybów: czy scena jest mniejsza od ekranu (powiększanie) - każdy z dwóch potoków ma tylko swoją drogę.
[[vk::constant_id(3)]]
const bool kFinalUpscale = true;
