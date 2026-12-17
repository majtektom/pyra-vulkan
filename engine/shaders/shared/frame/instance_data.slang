// =====================================================================================
// Dane obiektów rysowanych instancjami (jedno polecenie rysowania na wiele kopii tej samej siatki - las, trawa;
// set 0 binding 3). Wypełnia renderer co klatkę (osobny bufor na każdą klatkę w locie); czytają shared/object/instancing.slang
// (macierz) i shared/object/lod_fade.slang (przejście LOD). Układ = GpuInstanceData w render/push_constants.h (80 B) -
// nowe pole dopisać w obu miejscach.
// =====================================================================================

struct InstanceData
{
    column_major float4x4 model;
    float4 extra;               // x - lodFade obiektu (przejście poziomów szczegółów), yzw - wolne
};
[[vk::binding(3, 0)]] StructuredBuffer<InstanceData> instanceData;
