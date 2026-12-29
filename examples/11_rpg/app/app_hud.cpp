// HUD (rysowany co klatkę od nowa): życie i mikstury, misja ze znacznikiem celu, paski wrogów, liczby obrażeń,
// okno rozmowy, podpowiedź klawisza E, komunikaty, ekran śmierci, pauza i pomoc F1.
#include "app/rpg_app.h"

#include <algorithm>
#include <cmath>

#include "camera/camera_picking.h"
#include "feature/gui/gui.h"

namespace rpg {

using namespace engine3d;

namespace {
using Color = std::array<float, 4>;
const Color kWhite{1.0f, 1.0f, 1.0f, 1.0f};
const Color kGold{1.0f, 0.88f, 0.55f, 1.0f};
const Color kPanel{0.04f, 0.035f, 0.03f, 0.82f};
const Color kGrey{0.8f, 0.8f, 0.8f, 1.0f};

// Układ pada (setupInput w app_core.cpp) - pomoc otwarta przyciskiem View.
constexpr GamepadHelpRow kPadControls[] = {
    {"lewa gałka", "chód, mocniej wychylona - bieg"},
    {"prawa gałka", "obrót kamery"},
    {"B / wciśnięta lewa gałka", "sprint (przytrzymaj)"},
    {"RB", "szybki cios"},
    {"RT", "kopnięcie (odrzuca wrogów i skrzynie)"},
    {"A", "rozmowa, skrzynia, dalej w rozmowie"},
    {"X", "mikstura (+50 życia)"},
    {"krzyżak w górę", "szybszy upływ doby (x1 / x10 / x60)"},
    {"Menu", "pauza"},
    {"View", "ta pomoc"},
    {"w oknach", "lewa gałka - kursor, A - kliknięcie, B - wstecz"},
};

} // namespace

// Jedna lista sterowania: pomoc F1 w grze i okno "Sterowanie" w menu.
const std::vector<std::pair<std::string, std::string>>& RpgApp::controlsList() {
    static const std::vector<std::pair<std::string, std::string>> list = {
        {"W A S D", "chód (animacja chodu)"},
        {"Shift", "bieg"},
        {"Spacja", "sprint"},
        {"mysz", "obrót kamery, kółko - przybliżenie"},
        {"LPM / J", "szybki cios"},
        {"PPM / K", "kopnięcie (odrzuca wrogów i skrzynie)"},
        {"E", "rozmowa, skrzynia, dalej w rozmowie"},
        {"Q", "mikstura (+50 życia)"},
        {"T", "szybszy upływ doby (x1 / x10 / x60)"},
        {"Esc", "pauza / menu"},
        {"F1", "pomoc (na padzie View - układ pada)"},
        {"F10", "wyjście"},
    };
    return list;
}

// Napis HUD: y to górna krawędź liter (jak w prostokątach), silnik chce linii bazowej - różnicą jest wysokość liter.
void RpgApp::text(const std::string& s, float x, float y, float scale, Color color, float depth) {
    gui_->addOverlayText(s, x, y + gui_->letterHeight(scale), scale, color, depth);
}

// Napis HUD wyśrodkowany w poziomie względem cx; y jak w text().
void RpgApp::textCentered(const std::string& s, float cx, float y, float scale, Color color) {
    gui_->addOverlayTextCentered(s, cx, y + gui_->letterHeight(scale), scale, color, 0.93f);
}

// HUD: zdrowie, mikstury i amulet, cel zadania, podpowiedź interakcji, komunikaty, przyciemnienie pauzy.
void RpgApp::drawHud() {
    const Hero& h = world_.hero;
    // Życie i ekwipunek (lewy górny róg).
    gui_->addOverlayRect(16, 16, 300, 92, kPanel, 0.96f);
    text("Zdrowie", 28, 24, 0.5f, kGold);
    gui_->addOverlayRect(28, 54, 276, 18, {0.2f, 0.05f, 0.05f, 0.9f}, 0.95f);
    gui_->addOverlayBar(28, 54, 276, 18, h.hp / h.maxHp, {0.85f, 0.15f, 0.12f, 1.0f}, 0.94f);
    textCentered(std::to_string(static_cast<int>(std::ceil(h.hp))) + " / " + std::to_string(static_cast<int>(h.maxHp)), 166, 58.5f, 0.4f, kWhite);
    text("Mikstury: " + std::to_string(h.potions) + (h.hasRelic ? "    Amulet doliny" : ""), 28, 82, 0.42f, kGrey);

    // Misja (u góry na środku).
    const float cx = screenW_ * 0.5f;
    gui_->addOverlayRect(cx - 330, 14, 660, 64, kPanel, 0.96f);
    const bool powderMission = world_.quest == QuestStage::DestroyPowder || world_.quest == QuestStage::ReportPowder;
    textCentered(powderMission ? "Misja: Skład prochu" : "Misja: Amulet doliny", cx, 22, 0.5f, kGold);
    textCentered(world_.objectiveText(), cx, 50, 0.46f, kWhite);

    drawEnemyBars();
    drawObjectiveMarker();
    drawFloatingTexts(paused_ ? 0.0f : 1.0f / 60.0f);
    drawDialogue();

    // Podpowiedź klawisza E przy rozmówcy / skrzyni.
    if (!world_.dialogue.active() && world_.canInteract()) {
        const std::string hint = world_.interactHint();
        gui_->addOverlayRect(cx - 160, screenH_ * 0.62f, 320, 32, kPanel, 0.96f);
        textCentered(hint, cx, screenH_ * 0.62f + 11.0f, 0.46f, kGold);
    }

    // Komunikaty (lewa strona, pod paskiem życia).
    float my = 124.0f;
    for (const auto& m : world_.messages) {
        const float age = world_.time - m.time;
        const float alpha = std::clamp(8.0f - age, 0.0f, 1.0f);
        text(m.text, 24, my, 0.44f, {1.0f, 0.95f, 0.8f, alpha});
        my += 24.0f;
    }

    if (h.state == ActorState::Dead) {
        gui_->addOverlayRect(0, 0, screenW_, screenH_, {0.25f, 0.0f, 0.0f, 0.35f}, 0.97f);
        textCentered("POLEGŁEŚ", cx, screenH_ * 0.4f, 1.1f, {1.0f, 0.4f, 0.35f, 1.0f});
        textCentered("Powrót do wioski za " + std::to_string(static_cast<int>(std::ceil(h.respawnTimer))) + " s", cx,
                     screenH_ * 0.4f + 56.0f, 0.5f, kWhite);
    }
    if (world_.time - bannerTime_ < 6.0f) {
        textCentered("MISJA UKOŃCZONA", cx, screenH_ * 0.3f, 1.0f, kGold);
        textCentered("Dolina jest bezpieczna. Możesz dalej zwiedzać wyspę.", cx, screenH_ * 0.3f + 52.0f, 0.5f, kWhite);
    }
    if (paused_) gui_->addOverlayRect(0, 0, screenW_, screenH_, {0.0f, 0.0f, 0.0f, 0.4f}, 0.97f);   // okno pauzy - na wierzchu
    if (showHelp_ && !paused_) drawHelp();
    else text("F1 - sterowanie", screenW_ - 170.0f, screenH_ - 34.0f, 0.42f, kGrey);
}

// Znacznik celu: romb nad celem z odległością; cel za kamerą albo poza ekranem - strzałka przy krawędzi.
void RpgApp::drawObjectiveMarker() {
    if (world_.quest == QuestStage::Done || world_.dialogue.active()) return;
    const Vec3 goal = world_.objectivePos();
    // W walce o obóz celem jest najbliższy goblin - z bliska ma już swój pasek życia, znacznik by go zasłaniał.
    if (world_.quest == QuestStage::ClearCamp && distanceXZ(world_.hero.pos, goal) < 45.0f) return;
    const Vec3 above{goal.x, goal.y + 14.0f, goal.z};
    const float dist = distanceXZ(world_.hero.pos, goal);
    const std::string label = std::to_string(static_cast<int>(dist / 4.5f)) + " m";   // ~4,5 jednostki = 1 m
    float sx = 0.0f, sy = 0.0f;
    const bool front = worldToScreen(*camera_, above, screenW_, screenH_, sx, sy);
    const float margin = 40.0f;
    const bool onScreen = front && sx > margin && sx < screenW_ - margin && sy > 90.0f && sy < screenH_ - margin;
    const Color c{1.0f, 0.8f, 0.25f, 0.95f};
    if (onScreen) {
        // Romb z czterech kresek.
        gui_->addOverlayLine(sx, sy - 10, sx + 8, sy, 3.0f, c, 0.94f);
        gui_->addOverlayLine(sx + 8, sy, sx, sy + 10, 3.0f, c, 0.94f);
        gui_->addOverlayLine(sx, sy + 10, sx - 8, sy, 3.0f, c, 0.94f);
        gui_->addOverlayLine(sx - 8, sy, sx, sy - 10, 3.0f, c, 0.94f);
        textCentered(label, sx, sy + 14.0f, 0.42f, c);
        return;
    }
    // Poza ekranem: kierunek do celu względem kamery (w prawo / w lewo / za plecami).
    const Vec3 f = cameraForward();
    const Vec3 r = cross(f, Vec3{0.0f, 1.0f, 0.0f});
    const Vec3 d{goal.x - camPos_.x, 0.0f, goal.z - camPos_.z};
    const float side = d.x * r.x + d.z * r.z;
    const float ahead = d.x * f.x + d.z * f.z;
    const float ax = side >= 0.0f ? screenW_ - 70.0f : 70.0f;
    const float ay = ahead > 0.0f ? screenH_ * 0.45f : screenH_ * 0.7f;
    textCentered(side >= 0.0f ? "cel >>" : "<< cel", ax, ay, 0.55f, c);
    textCentered(label, ax, ay + 26.0f, 0.42f, c);
}

// Paski życia nad goblinami w pobliżu (tylko rannych albo walczących - spokojny obóz nie miga paskami).
void RpgApp::drawEnemyBars() {
    for (const Enemy& e : world_.enemies) {
        if (!e.alive || e.state == ActorState::Dead) continue;
        if (distanceXZ(e.pos, world_.hero.pos) > 140.0f) continue;
        if (e.hp >= e.maxHp && e.mind != EnemyMind::Chase) continue;
        // Model goblina ma ok. 0,96 m wysokości przed skalą - pasek tuż nad głową.
        const float top = e.pos.y + 0.96f * kGoblinScale * e.def->scale + 1.5f;
        float sx, sy;
        if (!worldToScreen(*camera_, {e.pos.x, top, e.pos.z}, screenW_, screenH_, sx, sy)) continue;
        const float w = e.def == &kChief ? 90.0f : 60.0f;
        gui_->addOverlayRect(sx - w * 0.5f - 1, sy - 1, w + 2, 9, {0.0f, 0.0f, 0.0f, 0.75f}, 0.955f);
        gui_->addOverlayBar(sx - w * 0.5f, sy, w, 7, e.hp / e.maxHp, {0.9f, 0.2f, 0.15f, 1.0f}, 0.95f);
        if (e.def == &kChief) textCentered(e.def->name, sx, sy - 22.0f, 0.4f, kGold);
    }
}

// Liczby obrażeń: unoszą się i znikają przez 1,2 s.
void RpgApp::drawFloatingTexts(float dt) {
    for (auto& f : floating_) {
        f.age += dt;
        float sx, sy;
        if (!worldToScreen(*camera_, {f.pos.x, f.pos.y + f.age * 6.0f, f.pos.z}, screenW_, screenH_, sx, sy)) continue;
        Color c = f.color;
        c[3] = std::clamp(1.2f - f.age, 0.0f, 1.0f);
        textCentered(f.text, sx, sy, 0.6f, c);
    }
    floating_.erase(std::remove_if(floating_.begin(), floating_.end(), [](const FloatingText& f) { return f.age > 1.2f; }),
                    floating_.end());
}

// Okno rozmowy na dole ekranu (bieżąca linia dialogu).
void RpgApp::drawDialogue() {
    if (!world_.dialogue.active()) return;
    const float w = std::min(900.0f, screenW_ - 80.0f), h = 110.0f;
    const float x = (screenW_ - w) * 0.5f, y = screenH_ - h - 40.0f;
    gui_->addOverlayRect(x, y, w, h, {0.08f, 0.06f, 0.04f, 0.88f}, 0.96f);
    gui_->addOverlayFrame(x, y, w, h, 2.0f, {0.7f, 0.55f, 0.3f, 1.0f}, 0.955f);
    text(world_.dialogue.lines[world_.dialogue.index], x + 22, y + 22, 0.52f, kWhite);
    text("[E] dalej  (" + std::to_string(world_.dialogue.index + 1) + "/" + std::to_string(world_.dialogue.lines.size()) + ")",
         x + w - 210, y + h - 32, 0.42f, kGold);
}

// Okno pomocy z listą klawiszy.
void RpgApp::drawHelp() {
    if (padHelp_) {
        drawGamepadHelp(*gui_, kPadControls, screenW_, screenH_);
        return;
    }
    const auto& controls = controlsList();
    const float w = 560.0f, h = 60.0f + static_cast<float>(controls.size()) * 26.0f;
    const float x = (screenW_ - w) * 0.5f, y = (screenH_ - h) * 0.5f;
    gui_->addOverlayRect(x, y, w, h, {0.06f, 0.05f, 0.04f, 0.92f}, 0.96f);
    text("Sterowanie", x + 20, y + 14, 0.55f, kGold);
    float ly = y + 50;
    for (const auto& [key, desc] : controls) {
        text(key, x + 24, ly, 0.45f, {0.75f, 0.9f, 1.0f, 1.0f});
        text(desc, x + 190, ly, 0.45f, kWhite);
        ly += 26.0f;
    }
}

// Licznik klatek w prawym górnym rogu (gra, pauza i menu).
void RpgApp::drawFps() {
    const int fps = static_cast<int>(engine_.getCurrentFPS() + 0.5f);
    const std::array<float, 4> c = fps >= 50 ? std::array<float, 4>{0.6f, 1.0f, 0.6f, 1.0f}
                                             : (fps >= 30 ? std::array<float, 4>{1.0f, 0.9f, 0.4f, 1.0f}
                                                          : std::array<float, 4>{1.0f, 0.45f, 0.4f, 1.0f});
    gui_->addOverlayRect(screenW_ - 118, 14, 104, 34, kPanel, 0.96f);
    text("FPS: " + std::to_string(fps), screenW_ - 106, 26, 0.46f, c);
    // Zegar gry obok licznika klatek (także w menu - świat żyje w tle).
    const std::string clock = world_.clockText() + (world_.isNight() ? "  (noc)" : "");
    gui_->addOverlayRect(screenW_ - 330, 14, 204, 34, kPanel, 0.96f);
    text(clock, screenW_ - 318, 26, 0.46f, world_.isNight() ? std::array<float, 4>{0.7f, 0.8f, 1.0f, 1.0f} : kGold);
}

// Menu główne: tytuł gry nad oknem menu, w tle świat (kamera krąży nad wioską). Ustawienia i sterowanie są wyższe
// od menu - przy nich tytuł znika, żeby nie wystawał spod okna.
void RpgApp::drawMenuTitle() {
    if (!menuWindow_->isVisible()) return;
    const float cx = screenW_ * 0.5f;
    const float top = std::max(30.0f, screenH_ * 0.5f - 300.0f);
    gui_->addOverlayRect(cx - 360, top - 30, 720, 120, kPanel, 0.96f);
    textCentered("AMULET DOLINY", cx, top, 1.3f, kGold);
    textCentered("Gobliny ukradły amulet chroniący wioskę. Odzyskaj go!", cx, top + 58, 0.5f, kWhite);
}

} // namespace rpg
