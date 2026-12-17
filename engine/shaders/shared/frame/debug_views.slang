// =====================================================================================
// Numery podglądów danych (debugView w UBO klatki) = RenderDebugView w engine/render/renderer.h - nowy podgląd:
// wartość enum, stała tutaj i nazwa w renderDebugViewName. 1..kDebugLastSurfaceView zastępują kolor powierzchni
// (surfaceDebugColor w surface_debug.slang, overdraw - deferred.slang), dalsze - przebieg końcowy (post/tonemap.slang).
// =====================================================================================

static const uint kDebugAlbedo = 1u;
static const uint kDebugNormals = 2u;
static const uint kDebugDepth = 3u;
static const uint kDebugRoughness = 4u;
static const uint kDebugMetallic = 5u;
static const uint kDebugOcclusion = 6u;
static const uint kDebugEmission = 7u;
static const uint kDebugClearcoat = 8u;
static const uint kDebugLightingOnly = 9u;
static const uint kDebugSunShadow = 10u;
static const uint kDebugCascades = 11u;
static const uint kDebugReflections = 12u;
static const uint kDebugOverdraw = 13u;          // ile razy shader G-Buffera policzył piksel (packGBuffer + mieszanie)
static const uint kDebugLastSurfaceView = 13u;
