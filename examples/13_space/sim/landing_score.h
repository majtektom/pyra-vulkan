#pragma once
// Ocena lądowania przy bazie: jak blisko wyznaczonego lądowiska, jak miękko i ile paliwa (Δv) zostało.
// Czysta reguła bez grafiki - liczy ją gra po przyziemieniu, sprawdzają testy.

namespace space {

enum class Medal { None, Bronze, Silver, Gold };

struct LandingScore {
    double baseDistance = 0.0;   // od środka lądowiska [m]
    double touchSpeed = 0.0;     // prędkość w chwili dotknięcia gruntu [m/s]
    double deltaV = 0.0;         // zapas Δv po lądowaniu (próżnia) [m/s]
    Medal medal = Medal::None;
};

// Progi medali [m od środka bazy]. Złoto wymaga też miękkiego przyziemienia - twarde opuszcza ocenę o jeden stopień.
inline constexpr double kGoldDistance = 50.0, kSilverDistance = 250.0, kBronzeDistance = 1000.0;
inline constexpr double kSoftTouch = 3.0;   // [m/s]

inline LandingScore scoreLanding(double baseDistance, double touchSpeed, double deltaV) {
    LandingScore s{baseDistance, touchSpeed, deltaV, Medal::None};
    int level = baseDistance < kGoldDistance ? 3 : baseDistance < kSilverDistance ? 2 : baseDistance < kBronzeDistance ? 1 : 0;
    if (level > 0 && touchSpeed > kSoftTouch) --level;
    s.medal = static_cast<Medal>(level);
    return s;
}

// Nazwa medalu do HUD.
inline const char* medalName(Medal m) {
    switch (m) {
    case Medal::Gold: return "ZŁOTO";
    case Medal::Silver: return "SREBRO";
    case Medal::Bronze: return "BRĄZ";
    case Medal::None: break;
    }
    return "bez medalu";
}

} // namespace space
