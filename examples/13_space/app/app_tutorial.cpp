// Samouczek "Pierwsza orbita": prowadzi gracza przez start i wejście na orbitę (podręcznik, rozdział 3.2).
// Każdy krok to polecenie (co nacisnąć), powód (dlaczego tak) i bieżąca wartość, na którą trzeba patrzeć. Krok zalicza
// się sam, gdy stan lotu to potwierdzi (np. SAS ustawiony na prograd, Ap powyżej 45 km) - nie liczy naciśnięć klawiszy.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

#include "app/space_app.h"
#include "feature/audio/audio_system.h"
#include "feature/gui/shape_overlay.h"
#include "sim/kepler.h"

namespace space {

std::string formatDistance(double m);
std::string formatTime(double s);

namespace {
const Color kTitle{0.40f, 0.86f, 1.0f, 1.0f}, kBody{0.92f, 0.95f, 1.0f, 1.0f}, kWhy{0.62f, 0.69f, 0.78f, 1.0f},
    kLive{1.0f, 0.78f, 0.30f, 1.0f}, kDone{0.45f, 1.0f, 0.55f, 1.0f}, kBad{1.0f, 0.38f, 0.30f, 1.0f};

struct TutorialText {
    const char* title;
    const char* what;   // co zrobić
    const char* why;    // dlaczego
};

// Teksty kroków w kolejności TutorialStep.
const TutorialText kSteps[] = {
    {"Zapłon", "F5 - szybki zapis (F9 wróci tutaj, gdy coś pójdzie źle). Potem Spacja: silnik rusza pełnym ciągiem.",
     "Zaczepy puszczają rakietę dopiero, gdy ciąg przewyższy jej ciężar."},
    {"Pochylenie na wschód", "Na wysokości 500 m przytrzymaj S przez ok. 0,8 s i puść. Dziób pochyli się ok. 18° w stronę litery E na kuli.",
     "Orbita to prędkość w bok, nie wysokość. Pionowo lecimy tylko tyle, by wyjść z najgęstszego powietrza."},
    {"Dziób zgodnie z lotem", "Gdy zielone kółko na kuli (kierunek lotu) dogoni dziób - ok. 6 s - naciśnij 1 (prograd).",
     "Odtąd dziób patrzy tam, gdzie lecimy, a grawitacja sama kładzie tor coraz bardziej w poziom - to zakręt grawitacyjny."},
    {"Wyłączenie silnika", "Patrz na Apocentrum w lewym panelu. Gdy dojdzie do 50 km - X.",
     "Ap to najwyższy punkt toru. Rakieta ma już energię, by tam dolecieć - resztę paliwa lepiej zużyć na górze."},
    {"Lot w górę", "Kropka (.) przyspiesza czas, przecinek (,) zwalnia. Poczekaj, aż wysokość przekroczy 32 km.",
     "Statek leci po elipsie: Ap 50 km, ale perycentrum głęboko pod ziemią. Nad atmosferą tor już się nie zmienia, więc można planować."},
    {"Plan okręgu", "M - mapa. Kliknij guzik \"Okrąg w Ap\" (panel PLANOWANIE MANEWRU po lewej), potem M zamyka mapę.",
     "Prędkość dodana w apocentrum podnosi przeciwną stronę orbity - perycentrum. Komputer liczy, ile jej trzeba."},
    {"Dziób na manewr", "Naciśnij 7 - SAS obróci dziób w stronę zaplanowanego zapłonu (niebieski znak z trzema kreskami na kuli).",
     "Silnik pcha tylko tam, gdzie patrzy dziób - obracamy się przed zapłonem, nie w trakcie."},
    {"Zapłon w apocentrum", "Kropka (.) przyspiesza czas - gra sama zwolni przed manewrem. Gdy \"Zapłon za\" (prawy panel) dojdzie do 00:00 - Z.",
     "Zapłon zaczyna się pół czasu pracy silnika przed Ap, żeby wypadł symetrycznie wokół niego."},
    {"Koniec zapłonu", "Patrz na MANEWR (m/s) w prawym panelu. Poniżej 40 m/s zmniejsz ciąg (Ctrl), przy 1 m/s - X.",
     "Pod koniec łatwo przestrzelić. Słabszy ciąg daje czas na reakcję."},
    {"ORBITA!", "Statek okrąża Modrą i bez silnika już nie spadnie. Na mapie \"Usuń\" kasuje wykonany węzeł.",
     "Dalej: Hohmann na wyższą orbitę (podręcznik 3.3, menu \"Misja z orbity Modrej\") albo cała misja na Rdzę."},
};
static_assert(std::size(kSteps) == static_cast<size_t>(TutorialStep::Done) + 1);

constexpr double kPitchHeight = 500.0, kCutoffAp = 50000.0, kCoastHeight = 32000.0;
} // namespace

const char* tutorialTitle(TutorialStep s) { return kSteps[static_cast<int>(s)].title; }

// Czy krok jest wykonany? live - liczba, na którą gracz ma teraz patrzeć.
bool SpaceApp::tutorialStepDone(TutorialStep step, std::string& live) const {
    const CelestialBody& b = sim_.ref();
    const OrbitElements el = computeElements(sim_.state(), b.mu);
    const double alt = length(sim_.state().r) - b.radius, ground = sim_.heightAboveGround();
    const double tilt = std::acos(std::clamp(dot(sim_.forward(), sim_.up()), -1.0, 1.0)) * 180.0 / kPi;
    char t[160];
    switch (step) {
    case TutorialStep::Ignite:
        live = sim_.controls.throttle > 0.0 ? "Zapłon - zaczepy zaraz puszczą" : "Rakieta stoi na wyrzutni";
        return sim_.launched();
    case TutorialStep::Pitch:
        if (ground < kPitchHeight) std::snprintf(t, sizeof(t), "Nad terenem %.0f m - czekaj do %.0f m", ground, kPitchHeight);
        else std::snprintf(t, sizeof(t), "Dziób od pionu: %.0f° (cel 15-20°)", tilt);
        live = t;
        return tilt > 12.0 && ground > kPitchHeight * 0.6;
    case TutorialStep::Prograde:
        std::snprintf(t, sizeof(t), "Dziób od pionu: %.0f°   SAS: %s", tilt, sasModeName(sim_.controls.sas));
        live = t;
        return sim_.controls.sas == SasMode::Prograde;
    case TutorialStep::Cutoff:
        live = "Apocentrum " + formatDistance(el.apoapsis - b.radius) + " / " + formatDistance(kCutoffAp);
        if (sim_.controls.throttle <= 0.0 && el.apoapsis - b.radius < kCutoffAp * 0.9) live += "  - za mało, Z i dalej";
        return sim_.controls.throttle <= 0.0 && el.apoapsis - b.radius > kCutoffAp * 0.9;
    case TutorialStep::Coast:
        live = "Wysokość " + formatDistance(alt) + " / " + formatDistance(kCoastHeight) + "   Ap " + formatDistance(el.apoapsis - b.radius);
        return alt > kCoastHeight;
    case TutorialStep::Plan:
        live = map_ ? "Mapa otwarta - guzik \"Okrąg w Ap\"" : "M - otwórz mapę";
        return !sim_.nodes.empty();
    case TutorialStep::Point:
        live = std::string("SAS: ") + sasModeName(sim_.controls.sas) + (map_ ? "   (M zamyka mapę)" : "");
        return sim_.controls.sas == SasMode::Maneuver && !sim_.nodes.empty();
    case TutorialStep::Burn:
        if (sim_.nodes.empty()) {
            live = "Węzeł zniknął - wróć do mapy (M) i \"Okrąg w Ap\"";
            return false;
        }
        live = "Zapłon za " + formatTime(sim_.nodeBurnStart() - sim_.time());
        return sim_.currentThrust() > 0.0;
    case TutorialStep::Trim: {
        const bool orbit = el.closed() && el.periapsis > b.radius + std::max(b.atmosphere.height, b.maxTerrain);
        std::snprintf(t, sizeof(t), "Manewr: zostało %.1f m/s   Pe ", sim_.nodes.empty() ? 0.0 : length(sim_.nodeRemaining()));
        live = t + (el.periapsis > b.radius ? formatDistance(el.periapsis - b.radius) : std::string("pod ziemią"));
        return orbit && sim_.controls.throttle <= 0.0;
    }
    case TutorialStep::Done:
        live = "Ap " + formatDistance(el.apoapsis - b.radius) + "   Pe " + formatDistance(el.periapsis - b.radius);
        return false;
    }
    return false;
}

// Co klatkę: zalicza bieżący krok, gdy stan lotu go potwierdza (kilka kroków naraz, jeśli gracz wyprzedził samouczek).
void SpaceApp::updateTutorial(float dt) {
    tutorialFlash_ = std::max(0.0f, tutorialFlash_ - dt);
    if (!tutorial_ || sim_.destroyed()) return;
    // Wczytany zapis z wyrzutni (F9) - samouczek wraca na początek.
    if (!sim_.launched() && tutorialStep_ != TutorialStep::Ignite) tutorialStep_ = TutorialStep::Ignite;
    std::string live;
    while (tutorialStep_ != TutorialStep::Done && tutorialStepDone(tutorialStep_, live)) {
        tutorialStep_ = static_cast<TutorialStep>(static_cast<int>(tutorialStep_) + 1);
        tutorialFlash_ = 1.2f;
        engine_.getAudio()->play("good", tutorialStep_ == TutorialStep::Done ? 0.8f : 0.35f);
    }
}

// Panel samouczka: na górze ekranu w locie, na dole na mapie (u góry mapy są guziki). Zwraca dolną krawędź panelu.
float SpaceApp::drawTutorial() {
    if (!tutorial_) return 0.0f;
    const float u = ui_, w = std::min(660.0f * u, screenW_ - 540.0f * u);
    struct Line {
        std::string text;
        float size;
        Color color;
    };
    std::vector<Line> lines;
    // Długie zdania dzielimy na linie mieszczące się w panelu.
    const auto wrap = [&](const std::string& str, float size, const Color& c) {
        std::string line, word;
        for (size_t i = 0; i <= str.size(); ++i) {
            if (i < str.size() && str[i] != ' ') {
                word += str[i];
                continue;
            }
            const std::string next = line.empty() ? word : line + " " + word;
            if (!line.empty() && textWidth(next, size) > w - 28 * u) {
                lines.push_back({line, size, c});
                line = word;
            } else {
                line = next;
            }
            word.clear();
        }
        if (!line.empty()) lines.push_back({line, size, c});
    };
    const int index = static_cast<int>(tutorialStep_);
    const TutorialText& s = kSteps[index];
    std::string live;
    (void)tutorialStepDone(tutorialStep_, live);
    if (sim_.destroyed()) {
        wrap("Statek zniszczony.  F9 - wczytaj zapis,  R - samouczek od nowa.", 16.0f, kBad);
    } else {
        wrap(s.what, 16.0f, kBody);
        wrap(s.why, 14.0f, kWhy);
        wrap(live, 16.0f, kLive);
    }
    float h = 40 * u;
    for (const Line& l : lines) h += l.size * 1.25f * u;
    const float x = (screenW_ - w) * 0.5f, y = map_ ? screenH_ - h - 60 * u : 12 * u;
    panel(x, y, w, h);
    if (tutorialFlash_ > 0.0f) shapes_->rect(x, y, w, 3 * u, {kDone[0], kDone[1], kDone[2], std::min(1.0f, tutorialFlash_)});
    char head[96];
    std::snprintf(head, sizeof(head), "SAMOUCZEK %d/%d:  %s", std::min(index + 1, static_cast<int>(TutorialStep::Done)),
                  static_cast<int>(TutorialStep::Done), s.title);
    text(head, x + 14 * u, y + 24 * u, 18.0f, tutorialStep_ == TutorialStep::Done ? kDone : kTitle);
    float ty = y + 26 * u;
    for (const Line& l : lines) {
        ty += l.size * 1.25f * u;
        text(l.text, x + 14 * u, ty, l.size, l.color);
    }
    return y + h;
}

} // namespace space
