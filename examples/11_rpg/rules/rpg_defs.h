#pragma once
/**
 * rpg_defs.h - wszystkie liczby gry w jednym miejscu: ruch, walka, przeciwnicy, misja, kamera.
 *
 * Jednostki świata: teren "wyspa" ma 20 jednostek na piksel heightmapy, postać ma ok. 8 jednostek wzrostu
 * (model glTF 1 m x skala 8), więc ~4,5 jednostki to 1 metr.
 */
#include <array>

namespace rpg {

// --- Modele i klipy animacji (nazwy z plików .glb) ---
constexpr const char* kHeroModel = "assets/models/gLTF/hooded-blade/hooded-blade.glb";
constexpr const char* kGoblinModel = "assets/models/gLTF/goblin/goblin.glb";
constexpr float kHeroScale = 8.0f;
constexpr float kGoblinScale = 8.0f;
constexpr float kGoblinFootOffset = 0.48f;   // goblin ma środek w połowie wzrostu - podnosimy o tyle x skala
constexpr float kChiefScale = 1.3f;          // herszt jest o 30% większy od zwykłego goblina

namespace clip {
constexpr const char* kIdle = "idle";
constexpr const char* kWalk = "walk_loop";
constexpr const char* kJog = "jog_fwd_loop";
constexpr const char* kSprint = "sprint_loop";
constexpr const char* kPunch = "punch_jab";
constexpr const char* kKick = "kick";
constexpr const char* kSwordAttack = "sword_attack";
constexpr const char* kSwordIdle = "sword_idle";
} // namespace clip

// Naturalna prędkość, z jaką porusza się postać w danym klipie (jednostki/s przy skali 8). Animacja jest
// odtwarzana z tempem prędkość / naturalna, więc stopy nie ślizgają się po ziemi.
constexpr float kWalkClipSpeed = 7.0f;
constexpr float kJogClipSpeed = 14.0f;
constexpr float kSprintClipSpeed = 26.0f;

// --- Bohater ---
constexpr float kHeroWalkSpeed = 8.0f;       // W - chód (domyślnie)
constexpr float kHeroJogSpeed = 17.0f;       // Shift - bieg
constexpr float kHeroSprintSpeed = 28.0f;    // Spacja - sprint
constexpr float kHeroAcceleration = 60.0f;   // jednostki/s^2 - rozpędzanie i hamowanie
constexpr float kHeroTurnRate = 12.0f;       // jak szybko postać obraca się w stronę ruchu
constexpr float kHeroMaxHp = 100.0f;
constexpr float kHeroRegenDelay = 6.0f;      // tyle sekund bez obrażeń, zanim ruszy regeneracja
constexpr float kHeroRegenPerSecond = 5.0f;
constexpr int kHeroStartPotions = 2;
constexpr float kPotionHeal = 50.0f;
constexpr float kRespawnDelay = 3.0f;
constexpr float kRadius = 2.6f;              // promień kolizji postaci

// --- Ataki ---
// duration - czas całego ataku (animacja jest do niego dopasowana), impact - ułamek czasu, w którym pada cios,
// range - zasięg od środka atakującego, arc - pół-kąt stożka trafienia (stopnie).
struct AttackDef {
    const char* clip;
    float duration;
    float impact;
    float damage;
    float range;
    float arcDegrees;
    float knockback;   // odrzut trafionego (jednostki)
};
// inline: jeden obiekt na cały program - gra porównuje adresy (&atk == &kHeroHeavy, def == &kChief), a zwykła
// stała constexpr w nagłówku miałaby osobną kopię (i inny adres) w każdym pliku .cpp.
inline constexpr AttackDef kHeroLight{clip::kPunch, 0.62f, 0.42f, 20.0f, 10.0f, 65.0f, 2.0f};
inline constexpr AttackDef kHeroHeavy{clip::kKick, 0.95f, 0.45f, 34.0f, 11.0f, 55.0f, 7.0f};
inline constexpr AttackDef kGoblinSword{clip::kSwordAttack, 1.25f, 0.52f, 13.0f, 9.5f, 60.0f, 1.5f};
inline constexpr AttackDef kChiefSword{clip::kSwordAttack, 1.45f, 0.52f, 22.0f, 11.5f, 70.0f, 4.0f};
constexpr float kSoftAimRange = 18.0f;       // atak obraca bohatera do najbliższego wroga w tym zasięgu

// --- Gobliny ---
struct EnemyDef {
    const char* name;
    float maxHp;
    float speed;          // pościg
    float aggroRange;     // widzi bohatera z tej odległości
    float leashRange;     // dalej od domu nie goni - wraca
    float attackCooldown; // przerwa między ciosami
    const AttackDef* attack;
    float scale;          // względem kGoblinScale
};
inline constexpr EnemyDef kGoblin{"Goblin", 70.0f, 15.0f, 60.0f, 170.0f, 0.7f, &kGoblinSword, 1.0f};
inline constexpr EnemyDef kChief{"Herszt goblinów", 230.0f, 13.0f, 70.0f, 200.0f, 0.9f, &kChiefSword, kChiefScale};
constexpr float kEnemyPatrolSpeed = 6.0f;
constexpr float kCorpseSeconds = 25.0f;      // po tylu sekundach martwy goblin znika

// --- Misja i świat ---
constexpr float kInteractRange = 14.0f;      // rozmowa / skrzynia (klawisz E)
constexpr float kCampArriveRange = 90.0f;    // od tej odległości obóz uznajemy za "osiągnięty"
constexpr float kCampMinDistance = 420.0f;   // obóz tyle-tyle od wioski
constexpr float kCampMaxDistance = 620.0f;
constexpr int kCampGoblins = 5;              // + herszt przy skrzyni
constexpr int kPatrolGoblins = 2;            // patrol na drodze między wioską a obozem
constexpr float kMaxWalkSlope = 0.62f;       // nachylenie (dy/dx), powyżej którego nie da się wejść
constexpr float kShoreMargin = 2.0f;         // tyle nad poziomem wody kończy się ląd

// --- Fizyka (engine/physics) - te same jednostki co świat (~4,5 j. = 1 m) ---
constexpr float kGravity = 44.0f;            // 9,81 m/s^2 x 4,5
constexpr float kActorCapsuleRadius = 1.8f;  // kapsuła postaci: promień i połowa odcinka (razem ~8 j. wzrostu)
constexpr float kActorCapsuleHalf = 2.2f;
constexpr float kCorpseMass = 35.0f;         // pokonana postać pada jak bezwładne ciało tej masy
constexpr float kCrateHalf = 2.0f;           // skrzynia 4 x 4 x 4 (~90 cm)
constexpr float kCrateMass = 25.0f;
constexpr float kBarrelRadius = 1.6f;        // beczka: kapsuła stojąca pionowo
constexpr float kBarrelHalf = 1.1f;
constexpr float kBarrelMass = 18.0f;
constexpr float kPotionRadius = 0.8f;
constexpr float kPotionMass = 1.0f;
constexpr float kPotionPickupRange = 7.0f;
constexpr int kPotionDropEvery = 2;          // co który pokonany goblin zostawia miksturę (herszt - zawsze)
// Prędkość nadawana przedmiotom trafionym ciosem: lekki cios ich trąca, kopnięcie odrzuca daleko.
constexpr float kLightStrikeSpeed = 14.0f;
constexpr float kHeavyStrikeSpeed = 34.0f;
constexpr float kDeathPushSpeed = 9.0f;      // pchnięcie ciała przy śmierci (przewraca się od ciosu)
constexpr float kThudSpeed = 9.0f;           // od tej prędkości zderzenia słychać stuknięcie
constexpr float kRagdollBlendSeconds = 0.2f; // przejście z ostatniej klatki animacji w pozę ragdolla

// --- Misja 2: skład prochu ---
constexpr float kDepotMinDistance = 330.0f;  // skład prochu tyle-tyle od wioski (w innym kierunku niż obóz)
constexpr float kDepotMaxDistance = 600.0f;
constexpr int kDepotGoblins = 4;
constexpr int kPowderBarrels = 5;
constexpr float kPowderFuse = 3.0f;          // lont po uderzeniu beczki (sekundy)
constexpr float kPowderChainFuse = 0.3f;     // beczka w zasięgu wybuchu odpala się prawie od razu
constexpr float kPowderImpactSpeed = 45.0f;  // tak mocne uderzenie odpala beczkę (odrzut z wybuchu, upadek z urwiska)
constexpr float kBlastRadius = 34.0f;
constexpr float kBlastDamage = 120.0f;       // obrażenia w środku wybuchu (maleją liniowo do brzegu)
constexpr float kBlastHeroFactor = 0.5f;     // bohater dostaje połowę (ostrzeżenie, nie natychmiastowa śmierć)
constexpr float kBlastSpeed = 38.0f;         // prędkość nadawana ciałom w środku wybuchu

// --- Nawigacja (A*) ---
constexpr float kNavCellSize = 5.0f;         // komórka siatki ~ średnica postaci
constexpr float kNavMargin = 220.0f;         // siatka obejmuje wioskę, obóz i skład z takim zapasem
constexpr float kRepathSeconds = 0.7f;       // co ile szukać trasy od nowa (cel w ruchu)

// --- Światło ogniska ---
// range = odległość połowy jasności; światło i cień sięgają 2,5 x dalej (55 j. ~ 12 m - krąg obozu, nie pół doliny),
// cień jest pełny do ~80% tego (44 j.).
constexpr float kCampfireLightRange = 22.0f;
constexpr float kCampfireDayIntensity = 3.0f;  // w dzień ledwie widać
constexpr float kCampfireNightIntensity = 9.0f;

// --- Latarnie przy domach i pochodnie przy namiotach (app_lights.cpp) ---
// Cień dostają 4 światła najbliżej bohatera (ognisko zawsze - shadowPriority); światła liczy renderer
// w klastrach, więc kilkanaście lamp kosztuje niewiele.
constexpr float kLanternLightRange = 7.0f;        // latarnia przy drzwiach: krąg przed domem
constexpr float kLanternNightIntensity = 5.0f;    // w dzień zgaszona
constexpr float kTorchLightRange = 8.0f;          // pochodnia przy wejściu do namiotu goblinów
constexpr float kTorchDayIntensity = 1.0f;
constexpr float kTorchNightIntensity = 6.0f;
constexpr float kLampsOnDaylight = 0.45f;         // poniżej tej jasności dnia zapalają się latarnie i okna
constexpr float kFogLightGlow = 12.0f;            // poświata lamp w mgle (JsonMap::setVolumetricFogLightGlow)

// --- Czas gry: doba i pory dnia ---
constexpr float kDayLengthSeconds = 1200.0f;   // pełna doba (24 h gry) trwa 20 minut
constexpr float kStartHour = 9.0f;             // nowa gra zaczyna się rano

// --- Kamera z trzeciej osoby ---
constexpr float kCamDistance = 30.0f;
constexpr float kCamMinDistance = 12.0f;
constexpr float kCamMaxDistance = 70.0f;
constexpr float kCamLookHeight = 7.0f;       // kamera patrzy na głowę, nie na stopy
constexpr float kCamCollisionRadius = 1.2f;  // kula rzucana od głowy do kamery (nie wchodzi w ściany)
constexpr float kCamMouseSensitivity = 0.0035f;
constexpr float kCamMinPitch = -0.25f;       // radiany: lekko od dołu ... stromo z góry
constexpr float kCamMaxPitch = 1.15f;

} // namespace rpg
