// HUD placu zabaw: statystyki fizyki, celownik, pomoc i debuger fizyki (linie 3D na nakładce GUI).
#include <algorithm>
#include <cstdio>

#include "camera/camera_component.h"
#include "core/entity.h"
#include "feature/gui/debug_lines_overlay.h"
#include "physics_demo.h"

namespace physdemo {

namespace {
using Color = std::array<float, 4>;
const Color kWhite{1.0f, 1.0f, 1.0f, 1.0f};
const Color kGold{1.0f, 0.85f, 0.4f, 1.0f};
const Color kGrey{0.8f, 0.8f, 0.85f, 1.0f};
const Color kPanel{0.05f, 0.05f, 0.08f, 0.72f};

// Nazwa trybu podglądu fizyki (F3 / PHYS_DEBUG).
const char* debugModeName(int mode) {
    switch (mode) {
    case 1: return "kształty, kontakty, przeguby";
    case 2: return "+ AABB i prędkości";
    case 3: return "kolory wysp + siatka terenu";
    default: return "wyłączony";
    }
}
} // namespace

// Debuger: linie z physics_debug (kształty fizyki, kontakty, przeguby...) w okolicy kamery, rzutowane na
// ekran. Widać je przez ściany - debuger pokazuje to, czego normalnie nie widać.
void PhysicsDemo::drawDebug() {
    debugDrawn_ = 0;
    if (debugMode_ == 0) return;
    DebugDrawOptions o;
    o.aabbs = debugMode_ >= 2;
    o.velocities = debugMode_ >= 2;
    o.colorByIsland = debugMode_ >= 3;
    o.terrainGrid = debugMode_ >= 3;
    o.terrainCenter = aimOrigin();
    o.terrainRadius = 16.0f;
    o.terrainStep = 2.0f;
    o.maxDistance = 70.0f;
    buildDebugLines(physics_, o, debugLines_);
    addVehicleLines(physics_, car_, debugLines_);
    debugDrawn_ = drawDebugLines3D(*gui_, *camera_, screenW_, screenH_, debugLines_, 1.5f);
}

// Statystyki fizyki (lewy górny róg) i celownik.
void PhysicsDemo::drawHud() {
    int awake = 0, sleeping = 0, dynamic = 0;
    for (const RigidBody& b : physics_.bodies()) {
        if (!b.alive || !b.isDynamic()) continue;
        ++dynamic;
        (b.sleeping ? sleeping : awake) += 1;
    }
    const float x = 14.0f;
    float y = 14.0f + gui_->letterHeight(0.42f);   // linia bazowa pierwszego wiersza
    gui_->addOverlayRect(6.0f, 6.0f, 560.0f, 301.0f, kPanel, 0.96f);
    auto text = [&](const std::string& s, const Color& c = kWhite) {
        gui_->addOverlayText(s, x, y, 0.42f, c);
        y += 21.0f;
    };
    char buf[160];
    text("FIZYKA - plac zabaw (H - pomoc)", kGold);
    std::snprintf(buf, sizeof(buf), "Ciała: %d (dynamiczne %d: w ruchu %d, uśpione %d)", physics_.bodyCount(), dynamic, awake, sleeping);
    text(buf);
    std::snprintf(buf, sizeof(buf), "Wyspy w ruchu: %d   przeguby: %zu", physics_.islandCount(), physics_.jointInfos().size());
    text(buf);
    const auto contacts = physics_.contactInfos();
    std::snprintf(buf, sizeof(buf), "Punkty kontaktu: %zu   ciepły start: %d", contacts.size(), physics_.warmStartedPoints());
    text(buf);
    std::snprintf(buf, sizeof(buf), "CCD [X]: %s   zatrzymania CCD: %d", physics_.continuousCollision ? "wł." : "WYŁ.", physics_.ccdHits());
    text(buf, physics_.continuousCollision ? kWhite : Color{1.0f, 0.5f, 0.4f, 1.0f});
    std::snprintf(buf, sizeof(buf), "Krok fizyki: %.2f ms   FPS: %d", lastStepMs_, static_cast<int>(engine_.getCurrentFPS() + 0.5f));
    text(buf);
    std::snprintf(buf, sizeof(buf), "Woda: %d zanurzonych   wyzwalacz: %d w środku (wejść: %d)   zerwane przeguby: %d",
                  waterSubmerged_, triggerInside_, triggerEntries_, brokenJoints_);
    text(buf);
    std::snprintf(buf, sizeof(buf), "Domino: %d / %zu przewróconych", dominoFallen_, dominoBodies_.size());
    text(buf);
    std::snprintf(buf, sizeof(buf), "Rozpad: rozbite bryły %d, odłamków %d, całych brył %zu", brokenBodies_, fragments_, breakables_.size());
    text(buf);
    text("Lab fizyki: pocisk 45°, wahadło, sprężyna, 3 odbicia", kGrey);
    std::snprintf(buf, sizeof(buf), "Debuger [F3]: %s%s", debugModeName(debugMode_), hideModels_ ? "  (modele ukryte)" : "");
    text(buf, debugMode_ ? kGold : kGrey);
    std::string state = paused_ ? "PAUZA (N - krok)" : (slowMotion_ ? "zwolnione x0,25" : "czas normalny");
    if (characterMode_) state += characterGround_ ? "   postać: na ziemi" : "   postać: w powietrzu";
    if (held_ != kInvalidBody) state += "   trzymasz ciało";
    if (vehicleMode_) {
        bool skid = false;
        for (int i = 0; i < car_.wheelCount(); ++i) skid |= car_.wheel(i).skidding;
        std::snprintf(buf, sizeof(buf), "   auto: %.0f km/h, koła na ziemi %d%s", car_.forwardSpeed(physics_) * 3.6f,
                      car_.wheelsOnGround(), skid ? ", poślizg" : "");
        state += buf;
    }
    text(state, paused_ ? Color{1.0f, 0.5f, 0.4f, 1.0f} : kGrey);
    if (debugMode_) {
        std::snprintf(buf, sizeof(buf), "Linie debugera: %zu (na ekranie %d)", debugLines_.size(), debugDrawn_);
        text(buf, kGrey);
    }

    // Celownik: kolor mówi, co jest na linii strzału (zielony - ciało dynamiczne do złapania).
    const RaycastHit hit = physics_.raycast(aimOrigin(), aimDirection(), 40.0f, ~0u, false);
    const bool grabbable = hit.hit && hit.body >= 0 && physics_.body(hit.body).isDynamic() && hit.body != characterBody_;
    const Color c = held_ != kInvalidBody ? kGold : (grabbable ? Color{0.3f, 1.0f, 0.4f, 1.0f} : kWhite);
    const float cx = screenW_ * 0.5f, cy = screenH_ * 0.5f;
    gui_->addOverlayLine(cx - 10.0f, cy, cx - 3.0f, cy, 2.0f, c);
    gui_->addOverlayLine(cx + 3.0f, cy, cx + 10.0f, cy, 2.0f, c);
    gui_->addOverlayLine(cx, cy - 10.0f, cx, cy - 3.0f, 2.0f, c);
    gui_->addOverlayLine(cx, cy + 3.0f, cx, cy + 10.0f, 2.0f, c);
}

// Okno pomocy z listą klawiszy.
void PhysicsDemo::drawHelp() {
    static constexpr GamepadHelpRow kPadControls[] = {
        {"lewa / prawa gałka", "ruch / kamera"},
        {"A", "lot w górę, w trybie postaci skok"},
        {"LB / wciśnięta gałka", "szybciej / lot w dół"},
        {"RT", "wystrzel kulę (z trzymanym ciałem - rzuć nim)"},
        {"LT (trzymaj)", "złap ciało, tkaninę albo linę pod celownikiem"},
        {"RB / X", "pocisk 200 m/s / wybuch w miejscu celownika"},
        {"krzyżak", "skrzynia (góra), kula (prawo), kapsuła (dół), ragdoll (lewo)"},
        {"Y / B", "tryb postaci / wsiądź do auta i wysiądź"},
        {"auto", "RT gaz, LT hamulec i wsteczny, lewa gałka skręt, A hamulec, LB ręczny"},
        {"View / Menu", "ta pomoc / wyjście"},
    };
    if (padHelp_) {
        drawGamepadHelp(*gui_, kPadControls, screenW_, screenH_);
        return;
    }
    static const std::pair<const char*, const char*> kControls[] = {
        {"WASD + mysz", "lot kamerą (Shift - szybciej, spacja / Ctrl - góra / dół)"},
        {"LPM", "wystrzel kulę (z trzymanym ciałem - rzuć nim); czerwony klocek domina startuje łańcuch"},
        {"PPM (trzymaj)", "złap ciało, tkaninę albo linę pod celownikiem (tkaninę naciągasz); kółko - odległość"},
        {"E", "wybuch w miejscu celownika"},
        {"1 / 2 / 3", "postaw skrzynię / kulę / kapsułę"},
        {"4 / 5", "postaw ragdoll / wieżę 5 skrzyń"},
        {"C", "tryb postaci: chodzenie kapsułą (schody, zbocza, ruchoma platforma, skok - spacja)"},
        {"B", "wsiądź do auta / wysiądź: W/S gaz i wsteczny, A/D skręt, spacja hamulec, Shift ręczny"},
        {"mur (z = -34)", "rozpad Voronoi: mur, kolumny i kryształ pękają od kuli, pocisku F i wybuchu E"},
        {"za mostem", "liny i tkaniny XPBD: flaga, hamak, skrzynia na linie - strzel w nie albo złap PPM"},
        {"F3", "debuger fizyki: kształty -> + AABB -> wyspy"},
        {"PHYS_SINGLE_THREAD=1", "fizyka jednowątkowa - porównanie wydajności"},
        {"ENGINE_PROFILE=1", "profil silnika; sekcje fizyki jako fizyka.*"},
        {"V", "ukryj modele (zostają kształty fizyki)"},
        {"P / N / T", "pauza / jeden krok / zwolnione tempo"},
        {"F", "pocisk 200 m/s (CCD: strzel nim w cienką stalową ścianę)"},
        {"X", "CCD wł./wył. (bez CCD pocisk przelatuje przez ściankę)"},
        {"R", "scena od nowa"},
        {"H / Esc", "pomoc (na padzie View - układ pada) / wyjście"},
    };
    const float w = 690.0f, h = 40.0f + 24.0f * static_cast<float>(std::size(kControls));
    const float x = screenW_ - w - 10.0f, y = 10.0f;
    gui_->addOverlayRect(x, y, w, h, kPanel, 0.96f);
    float ly = y + 10.0f + gui_->letterHeight(0.45f);   // linia bazowa
    gui_->addOverlayText("Sterowanie", x + 12.0f, ly, 0.45f, kGold);
    ly += 26.0f;
    for (const auto& [key, desc] : kControls) {
        gui_->addOverlayText(key, x + 12.0f, ly, 0.4f, {0.7f, 0.85f, 1.0f, 1.0f});
        gui_->addOverlayText(desc, x + 200.0f, ly, 0.4f, kWhite);
        ly += 24.0f;
    }
}

} // namespace physdemo
