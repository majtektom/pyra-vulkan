// PHYS_TEST=1: scenariusz sprawdzający każdą funkcję placu zabaw na prawdziwej scenie. Kroki wg klatek, a w trybie
// testu klatka = dokładnie jeden krok fizyki (1/60 s, PhysicsDemo::run) - 60 klatek to zawsze 1 s symulacji.
// Kamera ustawiana jest w kodzie (lookAt), narzędzia wołane bezpośrednio - bez myszy gracza.
#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>

#include "core/logger.h"
#include "physics_demo.h"
#include "core/env.h"

namespace physdemo {

// Wynik sprawdzenia testu do logu; błąd zwiększa licznik.
void PhysicsDemo::check(const char* name, bool ok) {
    if (!ok) ++testErrors_;
    LOG_INFO("[test] {}: {}", name, ok ? "OK" : "BŁĄD");
}

// Test PHYS_TEST: kroki wg numeru klatki (jedna klatka = jeden krok fizyki 1/60 s) - kolejne strefy sprawdzane po kolei.
void PhysicsDemo::runTestStep() {
    const int f = testFrame_++;
    auto pos = [&](BodyId id) { return physics_.valid(id) ? physics_.body(id).position : Vec3{}; };

    if (f == 90) {
        // Scena po 1,5 s: piramida i wieża stoją (ciepły start), most, huśtawka i kołyska na przegubach.
        const Vec3 top = pos(pyramidTopBody_);
        LOG_INFO("[test] scena: {} ciał, {} przegubów, szczyt piramidy y={:.2f} (start {:.2f})", physics_.bodyCount(),
                 physics_.jointInfos().size(), top.y, pyramidTop_.y);
        check("piramida skrzyń stoi", std::abs(top.y - pyramidTop_.y) < 0.15f && std::hypot(top.x - pyramidTop_.x, top.z - pyramidTop_.z) < 0.2f);
        check("przeguby: most, huśtawka i kołyska (ponad 20)", physics_.jointInfos().size() > 20);
        const Vec3 mid = pos(bridgeMid_);
        LOG_INFO("[test] most na zawiasach: środek y={:.2f} x={:.2f} (start 2.92)", mid.y, mid.x);
        check("most na zawiasach wisi między słupami (nie opada)", std::abs(mid.x) < 1.5f && mid.y > 2.0f);
    } else if (f == 100) {
        // Strzał w piramidę.
        lookAt({0.0f, 4.5f, 3.0f}, pyramidTop_);
        testMemo_ = pos(pyramidTopBody_);
        shootBall(45.0f);
    } else if (f == 170) {
        const float moved = length(pos(pyramidTopBody_) - testMemo_);
        LOG_INFO("[test] strzał: szczyt piramidy przesunięty o {:.2f} m", moved);
        check("kula wystrzelona z kamery zbija szczyt piramidy", moved > 0.3f);
    } else if (f == 180) {
        // Chwyt: górna skrzynia wieży.
        lookAt({-7.0f, towerTop_.y, 6.0f}, towerTop_);
        check("PPM: promień z celownika łapie skrzynię", tryGrab());
        testBody_ = held_;
        testMemo_ = pos(held_);
    } else if (f == 185) {
        lookAt({-7.0f, towerTop_.y, 6.0f}, {-7.0f, towerTop_.y + 4.0f, 12.0f});   // celownik w górę - ciało za nim
    } else if (f == 240) {
        const Vec3 p = pos(testBody_);
        LOG_INFO("[test] chwyt: skrzynia uniesiona o {:.2f} m", p.y - testMemo_.y);
        check("trzymane ciało podąża za celownikiem", held_ == testBody_ && p.y > testMemo_.y + 1.5f);
        throwHeld();
        check("LPM rzuca trzymanym ciałem", held_ == kInvalidBody && length(physics_.body(testBody_).linearVelocity) > 15.0f);
    } else if (f == 245) {
        // Rynna z siatki trójkątów: skrzynie zsunęły się z brzegów i leżą na dnie.
        float worst = 0.0f;
        for (BodyId id : meshZoneCrates_) worst = std::max(worst, std::abs(pos(id).x - halfpipeCenter_.x) + std::max(0.0f, pos(id).y - halfpipeCenter_.y - 1.0f));
        LOG_INFO("[test] rynna z siatki: skrzynie najdalej {:.2f} od dna", worst);
        check("siatka trójkątów: skrzynie zsuwają się na dno rynny", worst < 1.2f);
        // Bryły: stół (kształt złożony) stoi prosto, stos otoczek stoi, kamienie stoczyły się z pagórka.
        const RigidBody& table = physics_.body(tableBody_);
        const Vec3 top = pos(hullStackTop_);
        float rockDist = 1e9f;
        for (BodyId r : rockBodies_) rockDist = std::min(rockDist, std::hypot(pos(r).x - 30.0f, pos(r).z + 12.0f));
        LOG_INFO("[test] bryły: stół w={:.4f}, stos otoczek y={:.2f}, kamienie najbliżej {:.2f} od szczytu", table.orientation.w, top.y, rockDist);
        check("kształt złożony: stół stoi prosto", std::abs(table.orientation.w) > 0.999f);
        check("otoczki: stos 3 sześcianów stoi", std::abs(top.y - (shapeZone_.y + 2.0f)) < 0.1f);
        check("otoczki: kamienie stoczyły się z pagórka", rockDist > 5.0f);   // start 3,5 od szczytu
    } else if (f == 247) {
        // Woda i wyzwalacz: lekkie ciała pływają, kamienna skrzynia leży na dnie, strefa nad basenem
        // zgłosiła wejścia (spadające ciała) i nadal je liczy.
        const float floaterY = physics_.valid(waterFloaterBody_) ? pos(waterFloaterBody_).y : -100.0f;
        const float sinkY = physics_.valid(waterSinkBody_) ? pos(waterSinkBody_).y : 100.0f;
        LOG_INFO("[test] woda: pływak y={:.2f} (poziom {:.2f}), tona y={:.2f}, zanurzone {}; wyzwalacz: {} w środku (wejść {})",
                 floaterY, waterLevel_, sinkY, waterSubmerged_, triggerInside_, triggerEntries_);
        check("woda: lekkie ciała pływają na powierzchni", floaterY > waterLevel_ - 0.3f && waterSubmerged_ >= 3);
        check("woda: ciężka skrzynia opada na dno", sinkY < 0.7f);
        check("wyzwalacz: zgłasza wejścia i ciała w środku", triggerEntries_ >= 3 && triggerInside_ >= 2);
        // Zerwalna lina: szarpnięcie skrzyni przekracza breakForce i przegub pęka.
        if (physics_.valid(breakLoad_)) physics_.applyImpulse(breakLoad_, {0.0f, -400.0f, 0.0f});
    } else if (f == 248) {
        // Tkaniny XPBD po 4 s: skrzynia leży w hamaku (nad ziemią, pod rogami), lina ze skrzynią się nie rozciąga,
        // wiatr odchyla flagę od masztu.
        const Vec3 crate = pos(hammockCrate_), box = pos(ropeBox_);
        float ropeStretch = 0.0f, flagReach = 0.0f;
        for (const ClothView& v : cloths_) {
            if (v.cloth.isRope()) ropeStretch = v.cloth.currentLength() / v.cloth.restLength() - 1.0f;
            if (v.pattern == ClothView::Pattern::Flag)
                for (const Vec3& p : v.cloth.positions()) flagReach = std::max(flagReach, p.x - (clothZone_.x - 8.0f));
        }
        LOG_INFO("[test] tkaniny: skrzynia w hamaku y={:.2f}, skrzynia na linie y={:.2f}, rozciągnięcie liny {:.2f}%, flaga sięga {:.2f} m",
                 crate.y, box.y, ropeStretch * 100.0f, flagReach);
        // Rogi hamaka na y = 1,9; dno skrzyni (środek - 0,25) poniżej rogów = materiał ugiął się pod ciężarem.
        check("tkanina: hamak łapie skrzynię (wisi nad ziemią)", crate.y > 0.8f && crate.y - 0.25f < 1.85f &&
                                                                 std::abs(crate.z - clothZone_.z) < 1.0f);
        check("lina XPBD trzyma skrzynię 15 kg i się nie rozciąga", box.y > 1.5f && std::abs(ropeStretch) < 0.02f);
        check("flaga rozwiewa się na wietrze", flagReach > 1.5f);
    } else if (f == 250) {
        const float loadY = physics_.valid(breakLoad_) ? pos(breakLoad_).y : 100.0f;
        LOG_INFO("[test] zerwalna lina: zerwane przeguby {}, skrzynia y={:.2f}", brokenJoints_, loadY);
        check("przegub: szarpnięcie przekracza breakForce i zrywa linę", brokenJoints_ > 0);
        // CCD: szybka kula w cienką ścianę.
        const Vec3 wall = pos(thinWall_);
        lookAt({wall.x - 8.0f, 2.0f, wall.z}, {wall.x, 2.0f, wall.z});
        physics_.continuousCollision = true;
        shootBall(200.0f, 0.05f);
        testBody_ = views_.back().id;
        testValue_ = static_cast<float>(physics_.ccdHits());
    } else if (f == 280) {
        const float x = pos(testBody_).x, wallX = pos(thinWall_).x;
        LOG_INFO("[test] CCD wł.: kula x={:.2f} (ściana {:.2f}), zatrzymania CCD {}", x, wallX, physics_.ccdHits());
        check("CCD: pocisk 200 m/s zatrzymany na ściance 10 cm", x < wallX && physics_.ccdHits() > testValue_);
        const float fallenY = physics_.valid(breakLoad_) ? pos(breakLoad_).y : -10.0f;
        LOG_INFO("[test] zerwalna lina: skrzynia po 0,5 s y={:.2f}", fallenY);
        check("przegub: po zerwaniu skrzynia spadła swobodnie", fallenY < 2.4f);
        physics_.continuousCollision = false;
        shootBall(200.0f, 0.05f);
        testBody_ = views_.back().id;
    } else if (f == 310) {
        const float x = pos(testBody_).x, wallX = pos(thinWall_).x;
        LOG_INFO("[test] CCD wył.: kula x={:.2f}", x);
        check("bez CCD ta sama kula przelatuje przez ściankę", x > wallX);
        physics_.continuousCollision = true;
    } else if (f == 320) {
        // Wybuch przy obrotowym ramieniu: kule i kapsuły odlatują.
        lookAt({20.0f, 7.0f, -1.0f}, {20.0f, 0.5f, 6.0f});
        testMemo_ = {};
        int near = 0;
        for (const RigidBody& b : physics_.bodies()) near += b.alive && b.isDynamic() && length(b.position - Vec3{20, 0.5f, 6}) < 6.0f;
        testValue_ = static_cast<float>(near);
        explode();
    } else if (f == 325) {
        int fast = 0;
        for (const RigidBody& b : physics_.bodies()) fast += b.alive && b.isDynamic() && length(b.linearVelocity) > 3.0f;
        LOG_INFO("[test] wybuch: {} ciał w zasięgu, {} szybkich po wybuchu", static_cast<int>(testValue_), fast);
        check("wybuch odrzuca ciała w promieniu", fast >= 3);
    } else if (f == 330) {
        // Tryb postaci: z przodu schodów, marsz w stronę +X (8 stopni po 0,25 m i podest na 2 m).
        lookAt({stairsStart_.x - 3.0f, 1.7f, stairsStart_.z}, {stairsStart_.x + 2.0f, 1.7f, stairsStart_.z});
        toggleCharacter();
        check("C: tryb postaci tworzy kinematyczną kapsułę", characterMode_ && physics_.valid(characterBody_));
        testWalk_ = {1.0f, 0.0f, 0.0f};
        testValue_ = characterPos_.y;
        testMemo_ = characterPos_;
    } else if (f > 330 && f < 530) {
        testMemo_.y = std::max(testMemo_.y, characterPos_.y);
        if (characterPos_.x > stairsStart_.x + 5.8f) testWalk_ = {};   // na podeście - stop
    } else if (f == 530) {
        LOG_INFO("[test] postać: start y={:.2f}, najwyżej {:.2f}, x={:.2f}", testValue_, testMemo_.y, characterPos_.x);
        check("kontroler postaci wchodzi po schodach na podest (2 m)", testMemo_.y > 2.0f + characterSettings_.halfHeight);
        testWalk_ = {};
        toggleCharacter();
        check("wyjście z trybu postaci usuwa kapsułę", !characterMode_ && characterBody_ == kInvalidBody);
    } else if (f == 540) {
        // Debuger: wszystkie warstwy (wyspy, siatka terenu).
        lookAt({0.0f, 8.0f, -2.0f}, {0.0f, 1.0f, 12.0f});
        debugMode_ = 3;
    } else if (f == 545) {
        LOG_INFO("[test] debuger: {} linii, na ekranie {}, kontaktów {}", debugLines_.size(), debugDrawn_, physics_.contactInfos().size());
        check("debuger fizyki rysuje kształty, kontakty i siatkę", debugLines_.size() > 500 && debugDrawn_ > 100 &&
                                                                  !physics_.contactInfos().empty());
    } else if (f == 550) {
        // Reset sceny: ta sama liczba ciał co na starcie (strzały, wybuch i postać nie zostawiają śladów).
        const int before = initialBodies_;
        clearScene();
        buildScene();
        check("R: scena od nowa z tą samą liczbą ciał", physics_.bodyCount() == before);
        testValue_ = 0.0f;
    } else if (f > 550 && f < 670) {
        // Kołyska Newtona: odciągnięta pierwsza kula uderza w rząd - odskakuje ostatnia.
        if (physics_.valid(cradleLast_)) {
            const float v = length(physics_.body(cradleLast_).linearVelocity);
            if (v > testValue_) {
                testValue_ = v;
                cradleSnapshot_.clear();
                for (BodyId id : cradleBalls_) cradleSnapshot_.push_back(physics_.valid(id) ? length(physics_.body(id).linearVelocity) : 0.0f);
            }
        }
        if (physics_.valid(cradle2Last_)) {
            const float v = length(physics_.body(cradle2Last_).linearVelocity);
            if (v > cradle2Max_) {
                cradle2Max_ = v;
                cradle2Snapshot_.clear();
                for (BodyId id : cradle2Balls_) cradle2Snapshot_.push_back(physics_.valid(id) ? length(physics_.body(id).linearVelocity) : 0.0f);
            }
        }
    } else if (f == 670) {
        LOG_INFO("[test] kołyska Newtona: ostatnia kula najszybciej {:.2f} m/s", testValue_);
        for (size_t i = 0; i < cradleSnapshot_.size(); ++i) LOG_INFO("[test] kołyska w szczycie: kula {} v={:.2f}", i, cradleSnapshot_[i]);
        bool onlyLast = cradleSnapshot_.size() == cradleBalls_.size() && !cradleSnapshot_.empty();
        for (size_t i = 0; onlyLast && i + 1 < cradleSnapshot_.size(); ++i) onlyLast = cradleSnapshot_[i] < 0.4f;
        check("kołyska Newtona: pęd przechodzi przez rząd kul", testValue_ > 2.0f);
        check("kołyska Newtona: odbija się tylko ostatnia kula (nie kilka)", onlyLast);
        LOG_INFO("[test] kołyska na dwóch linach: ostatnia {:.2f} m/s", cradle2Max_);
        for (size_t i = 0; i < cradle2Snapshot_.size(); ++i) LOG_INFO("[test] kołyska 2 w szczycie: kula {} v={:.2f}", i, cradle2Snapshot_[i]);
        bool onlyLast2 = cradle2Snapshot_.size() == cradle2Balls_.size() && !cradle2Snapshot_.empty();
        for (size_t i = 0; onlyLast2 && i + 1 < cradle2Snapshot_.size(); ++i) onlyLast2 = cradle2Snapshot_[i] < 0.4f;
        check("kołyska na dwóch linach: pęd przechodzi przez rząd", cradle2Max_ > 2.0f);
        check("kołyska na dwóch linach: odbija się tylko ostatnia kula", onlyLast2);
        debugMode_ = 1;
    } else if (f == 680) {
        // Auto: wsiadamy (B), gaz do dechy z lekkim skrętem w lewo.
        toggleVehicle();
        check("B: wsiadanie do auta", vehicleMode_);
        testMemo_ = physics_.body(car_.chassis()).position;
        testThrottle_ = 1.0f;
        testSteer_ = 0.3f;
    } else if (f == 800) {
        const RigidBody& car = physics_.body(car_.chassis());
        const float speed = car_.forwardSpeed(physics_);
        const float moved = length(car.position - testMemo_);
        const float up = rotateVector(car.orientation, {0, 1, 0}).y;
        LOG_INFO("[test] auto: {:.1f} km/h po 2 s, przejechało {:.1f} m, koła na ziemi {}, 'w górę' {:.2f}", speed * 3.6f, moved,
                 car_.wheelsOnGround(), up);
        check("auto na promieniach: przyspiesza, jedzie na 4 kołach", speed > 6.0f && moved > 5.0f && car_.wheelsOnGround() == 4 && up > 0.9f);
        testThrottle_ = testSteer_ = 0.0f;
        toggleVehicle();
        check("B: wysiadanie z auta (ręczny zaciągnięty)", !vehicleMode_);
    } else if (f == 810) {
        const float springRange = labSpringMaxY_ - labSpringMinY_;
        float pendulumError = 100.0f;
        if (physics_.valid(labPendulumBall_)) {
            pendulumError = std::abs(length(physics_.body(labPendulumBall_).position - labPendulumAnchor_) - 2.5f);
        }
        LOG_INFO("[test] laboratorium: sprężyna ruch {:.2f} j. (min y {:.2f}), wahadło błąd długości {:.3f}",
                 springRange, labSpringMinY_, pendulumError);
        check("laboratorium: sprężyna drga i nie spada z zaczepu", springRange > 0.4f && labSpringMinY_ > 1.0f);
        check("laboratorium: wahadło trzyma długość 2,5 j.", pendulumError < 0.15f);
        // Domino: popchnięcie pierwszej kostki w kierunku drugiej ma przewrócić cały rząd.
        if (physics_.valid(dominoFirst_) && dominoBodies_.size() > 1) {
            // Przed popchnięciem wszystkie kostki stoją prosto (nic w nie nie wjechało - dawniej kula odrzucona
            // przez obrotowe ramię przewracała kilka kostek i fala stawała) i śpią (domino może zasypiać).
            int asleep = 0, upright = 0;
            for (BodyId id : dominoBodies_) {
                const RigidBody& b = physics_.body(id);
                asleep += b.sleeping ? 1 : 0;
                upright += rotateVector(b.orientation, {0.0f, 1.0f, 0.0f}).y > 0.99f ? 1 : 0;
            }
            LOG_INFO("[test] domino: przed popchnięciem stoi {}, śpi {} z {} kostek", upright, asleep, dominoBodies_.size());
            check("domino: przed popchnięciem wszystkie kostki stoją nietknięte", upright == static_cast<int>(dominoBodies_.size()));
            const RigidBody& first = physics_.body(dominoFirst_);
            const Vec3 dir = normalize(physics_.body(dominoBodies_[1]).position - first.position);
            physics_.applyImpulseAt(dominoFirst_, dir * 2.5f, first.position + Vec3{0.0f, 0.5f, 0.0f});
        }
    } else if (f == 1880) {
        LOG_INFO("[test] domino: przewróconych {} z {}", dominoFallen_, dominoBodies_.size());
        check("domino: popchnięcie pierwszej kostki przewraca cały rząd", dominoFallen_ == static_cast<int>(dominoBodies_.size()));
    } else if (f == 1882) {
        // Rozpad Voronoi: kula 45 m/s w środek muru rozbija trafiony blok na odłamki.
        lookAt(fractureZone_ + Vec3{0.0f, 1.4f, 8.0f}, fractureZone_ + Vec3{0.0f, 1.4f, 0.0f});
        debugMode_ = 0;   // zrzuty ekranu bez nakładki debugera
        testValue_ = static_cast<float>(brokenBodies_);
        testMemo_ = {static_cast<float>(wallBlocks()), 0.0f, 0.0f};
        shootBall(45.0f);
    } else if (f == 1905) {
        LOG_INFO("[test] rozpad: rozbite bryły {} (przed {:.0f}), odłamków {}, całych bloków muru {} (przed {:.0f})", brokenBodies_,
                 testValue_, fragments_, wallBlocks(), testMemo_.x);
        check("rozpad: kula rozbija blok muru na odłamki", wallBlocks() < static_cast<int>(testMemo_.x) && fragments_ >= 8);
    } else if (f == 1960) {
        // Wybuch przy krysztale na cokole rozbija go razem z najbliższymi blokami.
        lookAt(fractureZone_ + Vec3{4.0f, 3.0f, 9.5f}, fractureZone_ + Vec3{4.0f, 1.9f, 4.0f});
        testMemo_.y = physics_.valid(crystalBody_) ? 1.0f : 0.0f;
        testValue_ = static_cast<float>(brokenBodies_);
        explode();
    } else if (f == 1965) {
        LOG_INFO("[test] rozpad po wybuchu: rozbite bryły {} (przed {:.0f}), odłamków {}", brokenBodies_, testValue_, fragments_);
        const bool crystalWhole = std::any_of(breakables_.begin(), breakables_.end(), [&](const Breakable& b) { return b.id == crystalBody_; });
        check("rozpad: wybuch rozbija kryształ", testMemo_.y > 0.0f && !crystalWhole);
    } else if (f == 1995) {
        int fragmentsOk = 0, fragmentsLow = 0;
        for (const BodyView& v : views_) {
            if (v.ownedMesh.empty() || !physics_.valid(v.id)) continue;
            ++fragmentsOk;
            fragmentsLow += pos(v.id).y < -0.5f ? 1 : 0;
        }
        LOG_INFO("[test] odłamki po 0,5 s: {} na scenie, pod ziemią {}", fragmentsOk, fragmentsLow);
        check("rozpad: odłamki zostają nad ziemią", fragmentsOk > 0 && fragmentsLow == 0);
    } else if (f == 2000) {
        // PPM na fladze: chwyt trafia tkaninę (nie bryłę za nią), potem celownik w dół ściąga chwyconą cząstkę.
        // Celujemy w środek flagi tam, gdzie akurat jest (wiatr ją kołysze).
        Vec3 flagMid = clothZone_ + Vec3{-6.6f, 4.3f, 0.0f};
        for (const ClothView& v : cloths_)
            if (v.pattern == ClothView::Pattern::Flag) flagMid = v.cloth.position(v.cloth.index(v.cloth.columns() / 2, v.cloth.rows() / 2));
        lookAt(flagMid + Vec3{0.0f, 0.0f, 5.0f}, flagMid);
        const bool grabbed = tryGrab() && heldCloth_ >= 0;
        check("PPM chwyta flagę (tkaninę)", grabbed);
        const int p = grabbed ? cloths_[static_cast<size_t>(heldCloth_)].cloth.grabbedParticle() : -1;
        testMemo_ = p >= 0 ? cloths_[static_cast<size_t>(heldCloth_)].cloth.position(p) : Vec3{};
        testValue_ = static_cast<float>(p);
    } else if (f == 2005) {
        lookAt(aimOrigin(), aimOrigin() + Vec3{0.0f, -2.0f, -5.0f});   // celownik niżej
    } else if (f == 2060) {
        float y = testMemo_.y;
        if (heldCloth_ >= 0 && testValue_ >= 0.0f) y = cloths_[static_cast<size_t>(heldCloth_)].cloth.position(static_cast<int>(testValue_)).y;
        LOG_INFO("[test] chwyt flagi: cząstka y {:.2f} -> {:.2f}", testMemo_.y, y);
        check("ciągnięcie flagi celownikiem w dół naciąga ją", y < testMemo_.y - 0.4f);
        releaseCloth();
        check("puszczenie PPM zwalnia tkaninę", heldCloth_ < 0);
        LOG_INFO("[test] koniec, błędów: {}", testErrors_);
        if (!env::flag("PHYS_KEEP").value_or(false)) engine_.requestQuit();
    }
}

} // namespace physdemo
