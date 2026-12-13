#pragma once

/**
 * material_gallery - galeria kul z różnymi materiałami w przykładzie 15_lights_materials.
 *
 * Dziewięć rzędów kul przed kolorową ścianą (przez szkło widać ją załamaną):
 *  - szkło i przezroczystość: szkło czyste, matowe, barwione, mleczne, "diament" (duży współczynnik załamania),
 *    kula półprzezroczysta (zwykłe mieszanie alfa), wycinanie alfa, hologram (mieszanie dodające),
 *  - PBR bez tekstur: mat, plastik, chrom, złoto, miedź, metal chropowaty, świecenie, kolor z wierzchołków,
 *    lakier metalik (clearcoat),
 *  - mapowania: tekstura na UV, powtórzenia UV, mapa normalnych, mapa chropowatości, mapa metaliczności,
 *    mapa emisji, mapowanie trójplanarne, cieniowanie płaskie,
 *  - materiały z tekstur szumu: drewno lakierowane, granit, ceramika, guma, rdza, mokre i suche, mapa AO, lawa
 *    (przesuwanie UV w czasie),
 *  - efekty shadera forward: aksamit i tkanina (meszek), wosk, jadeit, skóra (rozpraszanie podpowierzchniowe),
 *    bańka mydlana, pancerz żuka, tytan anodowany (opalizacja), kryształ (rozszczepienie).
 * Wszystkie tekstury są liczone w kodzie (bez plików). Nad kulami napisy z nazwą materiału i jego parametrami.
 */
#include <string>
#include <vector>

#include "core/math.h"

namespace engine3d {
class Engine;
class Scene;
}

// Napis nad kulą: nazwa materiału i krótki opis parametrów.
struct GalleryLabel {
    engine3d::Vec3 position;   // punkt nad kulą, w który celuje napis
    std::string title;
    std::string detail;
};

// Buduje galerię (tekstury, materiały, siatki, encje); origin - środek podłogi galerii. Zwraca napisy do rysowania.
std::vector<GalleryLabel> createMaterialGallery(engine3d::Engine& engine, engine3d::Scene* scene,
                                                const engine3d::Vec3& origin);

// Co klatkę: napisy nad kulami w pobliżu kamery (rzut punktu świata na ekran, wyśrodkowane).
void drawGalleryLabels(engine3d::Engine& engine, const std::vector<GalleryLabel>& labels);
