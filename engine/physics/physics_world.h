#pragma once
/**
 * physics_world.h - świat fizyki: ciała sztywne, zderzenia, grawitacja, teren, zapytania.
 *
 *   PhysicsWorld physics;
 *   physics.setTerrain([&](float x, float z) { return terrain.getHeight(x, z); });
 *   BodyDesc crate;
 *   crate.shape = Shape::box({1, 1, 1});
 *   crate.position = {0, 50, 0};
 *   crate.mass = 20.0f;
 *   BodyId id = physics.createBody(crate);
 *   ...
 *   physics.step(dt);                          // co klatkę (wewnątrz stały krok 1/60 s)
 *   Vec3 p = physics.body(id).position;        // stan do narysowania
 *   physics.applyImpulse(id, {0, 0, 300});     // kopnięcie
 *
 * Krok symulacji (substep, stałe 1/60 s - wynik nie zależy od FPS):
 *   1. prędkości: grawitacja, siły, tłumienie,
 *   2. faza szeroka: drzewo AABB (aabb_tree.h, BVH) - tylko ciała w ruchu pytają o sąsiadów,
 *   3. faza wąska: kontakty par (collision.h) i kontakty z terenem,
 *   4. solver: impulsy w punktach kontaktu (Sequential Impulses) - odbicie i tarcie Coulomba, w każdym
 *      podkroku `solverIterations` iteracji (domyślnie 3),
 *      (ciepły start: impulsy dopasowanych kontaktów z poprzedniego kroku są punktem wyjścia),
 *   5. pozycje i obroty z prędkości; szybkie ciała sprawdza CCD (rzut kształtu po drodze - nie przelecą przez
 *      cienką ścianę), potem wypchnięcie przenikających ciał (korekta położenia),
 *   6. wyspy (grupy stykających się ciał) zasypiają razem, gdy wszystkie ich ciała od 0,5 s prawie się nie
 *      ruszają; ruch jednego ciała wyspy budzi całą wyspę.
 *
 * PhysicsWorld jest zwykłą wartością (kopiowalną) - nie trzyma wskaźników do gry ani callbacków z `this`;
 * zdarzenia zderzeń odczytuje się po kroku (contactEvents).
 */
#include <functional>
#include <vector>

#include "threading/task_system.h"

#include "physics/aabb_tree.h"
#include "physics/collision.h"
#include "physics/physics_types.h"

namespace engine3d::physics {

// Ciało sztywne: stan (pozycja, obrót, prędkości) i stałe (masa, bezwładność, materiał).
struct RigidBody {
    bool alive = false;
    BodyType type = BodyType::Dynamic;
    Shape shape;
    Vec3 position{};
    Quaternion orientation{0.0f, 0.0f, 0.0f, 1.0f};
    Vec3 linearVelocity{};
    Vec3 angularVelocity{};
    Vec3 force{};                 // suma sił z bieżącego kroku (zerowana po kroku)
    Vec3 torque{};                // suma momentów sił (applyForceAt), jak force
    float invMass = 0.0f;         // 0 = nieskończona masa (statyczne, kinematyczne)
    Vec3 invInertiaLocal{};       // odwrotność głównych momentów bezwładności w układzie ciała
    Matrix3 invInertiaWorld{};    // to samo w układzie świata (R * diag * R^T) - liczone z orientacji przez refreshInertia
    float friction = 0.6f;
    float restitution = 0.1f;
    float linearDamping = 0.05f;
    float angularDamping = 0.1f;
    float gravityScale = 1.0f;
    bool lockRotation = false;
    bool canSleep = true;
    bool sleeping = false;
    float sleepTimer = 0.0f;
    bool onGround = false;        // kontakt z terenem albo czymś pod spodem w ostatnim kroku (postacie)
    uint32_t layer = 1u;
    uint32_t collidesWith = ~0u;
    int collisionGroup = 0;
    int userId = -1;
    bool isTrigger = false;
    int proxy = -1;               // liść w drzewie AABB świata

    [[nodiscard]] bool isDynamic() const { return type == BodyType::Dynamic; }
};

class PhysicsWorld {
public:
    // --- Ciała ---
    BodyId createBody(const BodyDesc& desc);
    void destroyBody(BodyId id);
    [[nodiscard]] bool valid(BodyId id) const { return id >= 0 && id < static_cast<int>(bodies_.size()) && bodies_[id].alive; }
    [[nodiscard]] RigidBody& body(BodyId id) { return bodies_[id]; }
    [[nodiscard]] const RigidBody& body(BodyId id) const { return bodies_[id]; }
    [[nodiscard]] const std::vector<RigidBody>& bodies() const { return bodies_; }
    [[nodiscard]] int bodyCount() const;

    // --- Sterowanie ---
    void applyImpulse(BodyId id, const Vec3& impulse);                       // w środku masy
    void applyImpulseAt(BodyId id, const Vec3& impulse, const Vec3& point);  // w punkcie (też obrót)
    void applyForce(BodyId id, const Vec3& force);                           // przez bieżący krok
    void applyForceAt(BodyId id, const Vec3& force, const Vec3& point);      // w punkcie: siła + moment (zawieszenie pojazdu)
    void applyTorque(BodyId id, const Vec3& torque);                         // moment siły (silniki obrotowe, RCS statku)
    void setVelocity(BodyId id, const Vec3& velocity);
    void setTransform(BodyId id, const Vec3& position, const Quaternion& orientation);
    void wake(BodyId id);
    // Zmiana blokady obrotu (np. pokonany przeciwnik: postać przestaje "stać" i może się przewrócić).
    void setRotationLocked(BodyId id, bool locked);
    // Zmiana rodzaju ciała, np. postać kinematyczna (prowadzi ją gra) -> dynamiczna (pada bezwładnie po śmierci).
    void setBodyType(BodyId id, BodyType type, float mass);
    // Warstwa ciała i maska warstw, z którymi się zderza.
    void setCollisionFilter(BodyId id, uint32_t layer, uint32_t collidesWith);

    // --- Przeguby (ragdoll) ---
    JointId createJoint(const JointDesc& desc);
    void destroyJoint(JointId id);
    [[nodiscard]] bool validJoint(JointId id) const { return id >= 0 && id < static_cast<int>(joints_.size()) && joints_[id].alive; }
    // Odległość między punktami przegubu w obu ciałach (0 = idealnie złączone) - diagnostyka i testy.
    [[nodiscard]] float jointError(JointId id) const;
    // Kąt zawiasu (rad, od położenia przy tworzeniu) / przesunięcie suwaka / długość przegubu Distance.
    [[nodiscard]] float jointPosition(JointId id) const;
    // Silnik zawiasu / suwaka (np. drzwi otwierane klawiszem, winda): prędkość i maks. moment / siła.
    void setJointMotor(JointId id, bool enabled, float speed, float maxForce);
    // Reakcja przegubu z ostatniego podkroku (siła w punkcie i moment) - diagnostyka i warunki zerwania.
    [[nodiscard]] float jointForce(JointId id) const;
    [[nodiscard]] float jointTorque(JointId id) const;
    // Przeguby zerwane w ostatnim step() (przekroczyły breakForce / breakTorque i zostały usunięte).
    [[nodiscard]] const std::vector<JointBreakEvent>& jointBreakEvents() const { return jointBreakEvents_; }
    // Zmiana progu zerwania w trakcie gry (0 = nigdy).
    void setJointBreakLimits(JointId id, float breakForce, float breakTorque);

    // --- Świat ---
    void setGravity(const Vec3& g) { gravity_ = g; }
    [[nodiscard]] const Vec3& gravity() const { return gravity_; }
    // Pole grawitacji: przyspieszenie zależne od miejsca (planeta - ku jej środkowi, siły pływowe, studnia grawitacyjna).
    // Ustawione zastępuje stały wektor gravity() w ruchu ciał (wypór w wodzie dalej używa gravity()). Wołane dla każdego
    // ruchomego ciała w każdym podkroku, na wątku wywołującym step. Pusta funkcja = stała grawitacja.
    // Uwaga: funkcja z przechwyconym `this` przetrwa kopię PhysicsWorld - gra, która kopiuje świat (szybki zapis),
    // powinna ustawiać pole tuż przed step() i czyścić po nim.
    using GravityField = std::function<Vec3(const Vec3& position)>;
    void setGravityField(GravityField field) { gravityField_ = std::move(field); }
    [[nodiscard]] Vec3 gravityAt(const Vec3& position) const { return gravityField_ ? gravityField_(position) : gravity_; }
    // Przesunięcie początku układu (floating origin): wszystkie ciała przesuwają się o -offset, a ciała ruchome dostają
    // prędkość -velocityOffset (zmiana układu odniesienia na poruszający się). Fizyka liczy we float - przy współrzędnych
    // ~10 km krok floata to już milimetry, a przy 40 000 km - metry; gra trzyma prawdziwe położenie początku w double
    // i co jakiś czas przenosi go do gracza. Przesuwa też wodę, pamięć kontaktów (ciepły start) i drzewo AABB.
    // Teren (setTerrain) to funkcja współrzędnych świata - po przesunięciu gra musi podać go w nowym układzie.
    // Parametry przez wartość: wywołanie shiftOrigin(body(id).position, ...) przekazałoby referencję do pola, które funkcja
    // sama zmienia - po pierwszym ciele "przesunięcie" byłoby zerem.
    void shiftOrigin(Vec3 offset, Vec3 velocityOffset = {});
    // Opór powietrza (aerodynamiczny): F = -1/2 * gęstość * |v| * v * dragArea, gdzie v - prędkość ciała względem
    // powietrza (airVelocity - wiatr), dragArea = Cd * pole przekroju. Siła na jeden krok (jak applyForce), ograniczona tak,
    // żeby nie odwróciła prędkości (lekkie ciało w gęstym powietrzu). Bez punktu - w środku masy, z punktem - też moment
    // (spadochron nad środkiem masy ustawia ciało).
    void applyDrag(BodyId id, float density, float dragArea, const Vec3& airVelocity = {});
    void applyDragAt(BodyId id, float density, float dragArea, const Vec3& point, const Vec3& airVelocity = {});
    // Woda (wypór i opór) - dowolnie wiele obszarów.
    int addWater(const WaterVolume& water);
    void clearWater() { waters_.clear(); }
    [[nodiscard]] const std::vector<WaterVolume>& waters() const { return waters_; }
    // Część objętości ciała pod wodą (0..1) - np. do efektów plusku, "zamakania" prochu.
    [[nodiscard]] float submergedFraction(BodyId id) const;
    // Objętość kształtu (do gęstości: masa / objętość).
    [[nodiscard]] static float shapeVolume(const Shape& shape);
    // Teren jako pole wysokości (pusta funkcja = bez terenu).
    void setTerrain(HeightFunction height) { terrain_ = std::move(height); }
    [[nodiscard]] bool hasTerrain() const { return static_cast<bool>(terrain_); }

    // Symulacja o dt sekund: stałe kroki 1/60 s (resztę przenosi na następne wywołanie), najwyżej 8 na raz.
    void step(float dt);
    static constexpr float kFixedStep = 1.0f / 60.0f;

    // --- Zapytania ---
    // Pierwsze trafienie promienia (kierunek nie musi być znormalizowany). mask - warstwy ciał do sprawdzenia.
    [[nodiscard]] RaycastHit raycast(const Vec3& origin, const Vec3& direction, float maxDistance,
                                     uint32_t mask = ~0u, bool includeTerrain = true, BodyId ignore = kInvalidBody) const;
    // Ciała, których kształt przecina kulę (np. zasięg wybuchu, kopnięcia).
    [[nodiscard]] std::vector<BodyId> overlapSphere(const Vec3& center, float radius, uint32_t mask = ~0u) const;
    // Rzut kształtu: shape w (position, orientation) przesuwany o motion - pierwsze trafione ciało albo teren.
    // ignore - ciało pomijane (np. własna kapsuła postaci). Kształty przenikające się już na starcie są
    // pomijane, jeśli ruch od nich oddala (dzięki temu da się z nich wyjść).
    [[nodiscard]] ShapeCastHit shapeCast(const Shape& shape, const Vec3& position, const Quaternion& orientation,
                                         const Vec3& motion, uint32_t mask = ~0u, BodyId ignore = kInvalidBody,
                                         bool includeTerrain = true) const;
    [[nodiscard]] ShapeCastHit sphereCast(const Vec3& from, float radius, const Vec3& motion, uint32_t mask = ~0u,
                                          bool includeTerrain = true) const;
    // Przenikania kształtu z ciałami i terenem (normalna od ciała/terenu w stronę kształtu, głębokość) -
    // do wypychania postaci z przeszkód.
    [[nodiscard]] std::vector<Penetration> penetrations(const Shape& shape, const Vec3& position,
                                                        const Quaternion& orientation, uint32_t mask = ~0u,
                                                        BodyId ignore = kInvalidBody, bool includeTerrain = true) const;
    // Wyzwalacze: zdarzenia wejścia/wyjścia z ostatniego step() i ciała obecnie w wyzwalaczu.
    [[nodiscard]] const std::vector<TriggerEvent>& triggerEvents() const { return triggerEvents_; }
    [[nodiscard]] std::vector<BodyId> triggerOverlaps(BodyId trigger) const;
    // Zderzenia z ostatniego wywołania step (impuls większy niż minImpulse).
    [[nodiscard]] const std::vector<ContactEvent>& contactEvents() const { return events_; }
    void setContactEventThreshold(float minImpulse) { eventThreshold_ = minImpulse; }

    // Parametry solvera (domyślne wystarczą większości gier).
    // Krok 1/60 s dzielony na `substeps` podkroków, każdy z `solverIterations` iteracjami solvera. Kilka
    // krótkich kroków z małą liczbą iteracji zbiega dużo lepiej niż jeden długi z wieloma (wysoki stos
    // skrzyń stoi i zasypia zamiast się chwiać) - za cenę wykrywania kontaktów w każdym podkroku.
    int solverIterations = 3;
    int substeps = 4;
    // Zapas kontaktów spekulacyjnych: kontakt powstaje, gdy ciała są bliżej niż tyle (zanim się dotkną).
    float speculativeDistance = 0.02f;
    // Pamięć kolizji par z pudłami (jak "persistent contact manifold" w PhysX): para, która od ostatniego pełnego testu
    // przesunęła się względem siebie o mniej niż cacheLinearTolerance (i 5% grubości cieńszego kształtu) i obróciła
    // o mniej niż cacheAngularTolerance, nie liczy kolizji od nowa - punkty kontaktu jadą za ciałami, a głębokość
    // liczymy z ich bieżącego położenia. Leżące stosy i ściany skrzyń. false - pełny test w każdym podkroku.
    // Wynik różni się od pełnego testu w każdym podkroku tylko nieznacznie (ściana 600 skrzyń po 5 s: średnie położenie
    // różni się o mniej niż 1 mm), ale nie jest bit w bit ten sam.
    bool contactCaching = true;
    float cacheLinearTolerance = 0.005f;   // m
    float cacheAngularTolerance = 0.01f;   // rad (ok. 0,6 stopnia)
    int cacheRefreshSubsteps = 4;          // pełny test co najmniej co tyle podkroków (4 = raz na krok)
    [[nodiscard]] int cachedPairs() const { return cachedPairs_; }   // pary z pamięci w ostatnim podkroku
    float penetrationSlop = 0.005f;    // przenikanie tolerowane bez korekty (mniej drgań w spoczynku)
    float correctionFactor = 0.6f;     // jaka część przenikania jest usuwana w jednym kroku
    float sleepLinearSpeed = 0.15f;
    float sleepAngularSpeed = 0.15f;
    float sleepDelay = 0.5f;
    bool continuousCollision = true;   // CCD: szybkie ciała nie przelatują przez cienkie przeszkody
    bool warmStarting = true;          // ciepły start solvera (stabilniejsze stosy przy mniejszej liczbie iteracji)
    // Jak solver kontaktów dzieli pracę na wątki (gdy jest TaskSystem i dość kontaktów):
    //   Islands  - niezależne wyspy (grupy stykających się ciał) na różnych wątkach; nic nie daje, gdy wszystko
    //              tworzy jedną wielką wyspę (stos, tłum),
    //   Coloring - kolorowanie grafu kontaktów: w jednym "kolorze" żadne dwa kontakty nie mają wspólnego ciała
    //              dynamicznego, więc liczą się równolegle bez wyścigów; kolory idą po kolei,
    //   Auto     - kolorowanie, gdy największa wyspa ma ponad połowę kontaktów, inaczej wyspy.
    enum class ParallelSolver { Auto, Islands, Coloring };
    ParallelSolver parallelSolver = ParallelSolver::Auto;
    // Solver kontaktów SIMD (contact_solver_wide.cpp): kontakty kolorowane i liczone paczkami po 8, na jednym i na wielu
    // wątkach. Włączany przy co najmniej 64 kontaktach; false - zwykły solver (porównania, 12_physics: PHYS_SIMD=0).
    bool simdSolver = true;
    // Szerokość SIMD solvera: 0 - wybór wg procesora w czasie działania (AVX2: 8 kontaktów jedną instrukcją, inaczej
    // SSE: dwie połówki po 4; core/cpu_features.h, ENGINE_SIMD=sse), 4 - zawsze SSE, 8 - AVX2, jeśli procesor go ma.
    // Wynik jest ten sam we wszystkich wariantach (te same działania w tej samej kolejności, bez FMA).
    int simdLanes = 0;
    [[nodiscard]] int wideLanes() const;   // szerokość, której solver faktycznie używa (4 albo 8)
    float maxAngularSpeed = 60.0f;     // bezpiecznik: szybciej (rad/s) nic w grze się nie kręci
    float warmStartFactor = 1.0f;      // jaka część zeszłego impulsu jest punktem wyjścia (1 = cały)
    // Limit impulsu startowego (jako zmiana prędkości punktu, m/s): ciało zgniatane między dwiema nieruchomymi
    // przeszkodami (np. beczka wciskana przez postać kinematyczną w ścianę) nie ma rozwiązania - bez limitu
    // impuls przenoszony z kroku na krok rósł bez końca i wystrzeliwał ciało.
    float warmStartMaxSpeed = 3.0f;

    // Podgląd dla debugera fizyki (physics_debug.h): kontakty i przeguby z ostatniego kroku, numer wyspy
    // każdego ciała (-1 = statyczne, kinematyczne, martwe), teren.
    [[nodiscard]] std::vector<ContactInfo> contactInfos() const;
    [[nodiscard]] std::vector<JointInfo> jointInfos() const;
    [[nodiscard]] std::vector<int> islandIds() const;
    [[nodiscard]] const HeightFunction& terrain() const { return terrain_; }

    [[nodiscard]] const AabbTree& broadphaseTree() const { return tree_; }
    // Szeroka (4-kierunkowa) kopia drzewa do zapytań - przed serią wielu zapytań broadphaseTree() (np. tłum: jedno
    // na agenta). Koszt ok. 20 ns na ciało, gdy coś się zmieniło; nie wołać równolegle z zapytaniami. step() robi
    // to sam, gdy przebudowanych ciał jest dość dużo (AabbTree::prepareQueries).
    void prepareQueries() { tree_.prepareQueries(); }

    // Równoległość jest wstrzykiwana przez właściciela wątków (engine3d::JobSystem implements TaskSystem).
    // Bez TaskSystem fizyka liczy na jednym wątku (tak działają testy bez okna).
    void setTaskSystem(TaskSystem* system) { taskSystem_ = system; }
    // Rozdziela pracę [0, count) na kawałki po chunkSize między wątki puli (TaskSystem); bez puli - wszystko na tym wątku.
    [[nodiscard]] bool parallel() const { return taskSystem_ != nullptr; }
    void runParallel(int count, int chunkSize, const std::function<void(int, int)>& fn) const {
        if (taskSystem_) taskSystem_->run(count, chunkSize, fn);
        else fn(0, count);
    }

    // Diagnostyka (testy, debug).
    [[nodiscard]] int islandCount() const { return islandCount_; }        // wyspy nieuśpionych ciał
    [[nodiscard]] int warmStartedPoints() const { return warmStarted_; }  // kontakty dopasowane w ostatnim kroku
    [[nodiscard]] int ccdHits() const { return ccdHits_; }                // ciała zatrzymane przez CCD (od początku)
    [[nodiscard]] int contactColorCount() const { return static_cast<int>(contactColors_.size()); }   // kolory w ostatnim podkroku (0 - bez kolorowania)

private:
    struct SolverPoint {
        Vec3 rA, rB;              // od środków mas do punktu kontaktu
        Vec3 tangent[2];
        float normalMass = 0.0f, tangentMass[2] = {0.0f, 0.0f};
        float bias = 0.0f;        // prędkość odbicia (restitution)
        float normalImpulse = 0.0f, tangentImpulse[2] = {0.0f, 0.0f};
        float positionBias = 0.0f;   // prędkość "rozsuwania" przenikania (split impulse)
        float pseudoImpulse = 0.0f;
        float depth = 0.0f;
        Vec3 position;
        Vec3 localA, localB;      // punkt w układach ciał A i B (dopasowanie kontaktu do zeszłego kroku)
    };
    // Pamięć kolizji pary (contactCaching): stan z ostatniego PEŁNEGO testu. Wynik testu zależy tylko od kształtów
    // i położenia B względem A - póki oba prawie się nie zmieniły, punkty przenosimy za ciałami zamiast liczyć od nowa.
    struct ShapeSignature {
        ShapeType type = ShapeType::Sphere;
        float radius = 0.0f, halfHeight = 0.0f;
        Vec3 halfExtents{};
        bool operator==(const ShapeSignature&) const = default;
    };
    struct ContactCache {
        bool valid = false;            // false - kontakt bez pamięci (teren, siatki, kształty złożone, kule i kapsuły)
        int count = 0;                 // liczba punktów
        int age = 0;                   // ile podkroków przeniesiono punkty od pełnego testu
        ShapeSignature shapeA, shapeB; // kształty przy pełnym teście (gra może podmienić kształt albo slot ciała)
        Vec3 relPos;                   // środek B w układzie A
        Quaternion relRot;             // obrót B względem A
        Vec3 normal;                   // normalna (od A do B) w układzie A
        Vec3 anchorA[4], anchorB[4];   // punkt na powierzchni A (układ A) i na powierzchni B (układ B)
    };
    struct SolverContact {
        BodyId a, b;              // b może być kTerrainBody
        Vec3 normal;
        float friction, restitution;
        int pointCount = 0;
        SolverPoint points[4];
        ContactCache cache;
    };

    // Przegub: punkty i osie w układach ciał + dane solvera z bieżącego kroku.
    // Jednowymiarowe ograniczenie prędkości (wiersz Jakobianu): część liniowa wzdłuż n w punktach rA/rB i część
    // kątowa u. Prędkość wzdłuż wiersza: dot(n, vB - vA) + dot(angB, wB) - dot(angA, wA). Impuls sumaryczny
    // w przedziale [lower, upper] (limit - jednostronny, silnik - do maks. siły), gamma > 0 - wiersz miękki.
    struct Row {
        Vec3 n, angA, angB;
        float mass = 0.0f, bias = 0.0f, gamma = 0.0f;
        float lower = -1e30f, upper = 1e30f;
        float impulse = 0.0f;
    };
    struct Joint {
        bool alive = false;
        JointType type = JointType::Ball;
        BodyId a = -1, b = -1;
        Vec3 localA, localB;          // punkt przegubu w układach A i B
        Vec3 axisA, axisB;            // oś stożka w układach A i B
        float swingLimit = 3.2f;
        float friction = 0.0f;
        // solver
        Vec3 rA, rB;
        Vec3 kInv[3];                 // odwrotność macierzy masy efektywnej 3x3 (wiersze)
        Vec3 bias, impulse;
        bool swingActive = false;
        Vec3 swingAxis;
        float swingMass = 0.0f, swingBias = 0.0f, swingImpulse = 0.0f;
        float frictionMass = 0.0f, maxFriction = 0.0f;
        Vec3 frictionImpulse;
        // Zawias / suwak / dystans
        Vec3 refA, refB;              // zawias: wektor odniesienia kąta (prostopadły do osi) w A i w B
        Quaternion relRest;           // suwak: obrót B względem A przy tworzeniu
        bool enableLimit = false, enableMotor = false;
        float lower = 0.0f, upper = 0.0f, motorSpeed = 0.0f, maxMotorForce = 0.0f;
        float length = 0.0f, frequencyHz = 0.0f, dampingRatio = 0.5f;
        bool rope = false;
        Row rows[8];
        int rowCount = 0;
        bool usesPoint = true;        // Ball / Hinge - blok punktowy 3x3
        float breakForce = 0.0f, breakTorque = 0.0f;
        float reactionForce = 0.0f, reactionTorque = 0.0f;   // z ostatniego podkroku
    };

    void substep(float h);
    void prepareJoints(float h);
    void solveJoints();
    void solveJoint(Joint& j);
    void solveVelocities(int iteration);
    void solveContact(SolverContact& c, int iteration);
    void solvePseudoVelocities();
    void solvePseudoContact(SolverContact& c, int iteration);
    void buildSolverIslands();
    void updateJointBreaks(float h);
    void correctJoints();
    void prepareJointRows(Joint& j, float h);
    Row makeRow(const Joint& j, const Vec3& n, const Vec3& rA, const Vec3& rB, const Vec3& u, float bias) const;
    void solveRow(Joint& j, Row& r);
    template <class AddFn>
    void addLimitRows(const Joint& j, float value, const Vec3& n, const Vec3& rA, const Vec3& rB, const Vec3& u, float h,
                      AddFn&& add) const;
    [[nodiscard]] float hingeAngle(const Joint& j) const;
    void integrateVelocities(float h);
    void detectContacts();
    void prepareContacts(float h);
    // Jeden kontakt: ramiona, masy efektywne, bias, dopasowanie ciepłego startu. Nie zmienia ciał - można liczyć równolegle.
    // Zwraca liczbę dopasowanych punktów, w approach - najszybsze zbliżanie (do zdarzeń zderzeń).
    int prepareContact(SolverContact& c, int previousFirst, float h, float& approach) const;
    void integratePositions(float h);
    void applyPseudoImpulse(SolverContact& c, const SolverPoint& p, float impulse);
    void continuousCollisionPass(float h);
    void applyBuoyancy(float h);
    void updateTriggerEvents();
    void submergedPart(const RigidBody& b, float& fraction, Vec3& center) const;
    void wakeTouchedIslands();
    void updateSleep(float h);
    void rememberContacts();
    int findIslandRoot(int i);
    void addContact(const Manifold& m, const ContactCache* cache = nullptr);
    [[nodiscard]] bool cacheable(const RigidBody& a, const RigidBody& b) const;
    void fillCache(const Manifold& m, ContactCache& cache) const;
    // Moved - para przesunęła się za bardzo (pełny test), Contact - punkty przeniesione, Separated - rozeszły się.
    enum class CacheResult { Moved, Contact, Separated };
    [[nodiscard]] CacheResult refreshFromCache(const ContactCache& cache, const RigidBody& a, const RigidBody& b, float margin,
                                               Manifold& out) const;
    [[nodiscard]] static ShapeSignature shapeSignature(const Shape& s) {
        return {s.type, s.radius, s.halfHeight, s.halfExtents};
    }
    void computeMassProperties(RigidBody& b, float mass) const;
    [[nodiscard]] static Vec3 applyInvInertia(const RigidBody& b, const Vec3& v) { return b.invInertiaWorld * v; }   // I^-1 w świecie razy v
    static void refreshInertia(RigidBody& b);   // invInertiaWorld z orientacji (po każdej zmianie orientacji lub masy)
    [[nodiscard]] Vec3 velocityAt(BodyId id, const Vec3& r) const;
    void applyImpulsePair(SolverContact& c, const SolverPoint& p, const Vec3& impulse);
    [[nodiscard]] bool canCollide(const RigidBody& a, const RigidBody& b) const;
    [[nodiscard]] bool jointed(BodyId a, BodyId b) const;
    void rebuildJointedPairs();
    [[nodiscard]] ShapeInstance instance(const RigidBody& b) const { return {&b.shape, b.position, b.orientation}; }
    void bodyAabb(const RigidBody& b, Vec3& lo, Vec3& hi) const;
    void updateProxy(BodyId id);
    void updateBroadPairs();
    void markProxyMoved(BodyId id);
    // Ciała, których gruby AABB w drzewie przecina [lo, hi] (kandydaci - dokładny test robi wołający).
    template <class Fn>
    void forEachCandidate(const Vec3& lo, const Vec3& hi, Fn&& fn) const {
        tree_.query(lo, hi, [&](int id) {
            fn(static_cast<size_t>(id));
            return true;
        });
    }

    std::vector<RigidBody> bodies_;
    // Pseudo-prędkości split impulse (na ciało, tylko w trakcie podkroku): rozsuwają przenikanie przy całkowaniu
    // położenia, ale nie zostają w prawdziwej prędkości - korekta nie dodaje energii (ciało nie "odskakuje").
    std::vector<Vec3> pseudoLinear_, pseudoAngular_;
    AabbTree tree_;                     // faza szeroka i zapytania (liść = ciało)
    std::vector<BodyId> freeSlots_;
    std::vector<SolverContact> contacts_;
    std::vector<Joint> joints_;
    std::vector<uint64_t> jointedPairs_;   // pary ciał połączone przegubem (posortowane) - nie zderzają się ze sobą
    std::vector<JointId> freeJoints_;
    std::vector<JointBreakEvent> jointBreakEvents_;
    std::vector<JointId> brokenJoints_;   // pamięć wielokrotnego użytku (updateJointBreaks)
    std::vector<ContactEvent> events_;
    std::vector<Vec3> aabbLo_, aabbHi_;
    HeightFunction terrain_;
    Vec3 gravity_{0.0f, -9.81f, 0.0f};
    GravityField gravityField_;
    float accumulator_ = 0.0f;
    float eventThreshold_ = 1.0f;
    // Ciepły start: kontakty z poprzedniego kroku. Lista kontaktów jest zawsze posortowana kluczem pary (contactKey -
    // detectContacts wplata kontakty z terenem między pary), więc kontakty tej samej pary z obu kroków znajduje jedno
    // wspólne przejście obu list (prepareContacts), bez mapy.
    std::vector<SolverContact> previousContacts_;
    std::vector<int> contactPrevious_;   // prepareContacts: pierwszy kontakt tej pary w previousContacts_ (-1 - brak)
    std::vector<Vec3> prevPositions_;   // CCD: położenia przed całkowaniem
    std::vector<WaterVolume> waters_;
    std::vector<std::pair<BodyId, BodyId>> triggerPairs_, newTriggerPairs_;   // (wyzwalacz, ciało), posortowane
    std::vector<TriggerEvent> triggerEvents_;
    std::vector<int> islandParent_;     // wyspy (union-find) - pamięć wielokrotnego użytku
    std::vector<char> sleepReady_, sleepIslandReady_, sleepCounted_;   // bufory updateSleep (bez alokacji co krok)
    TaskSystem* taskSystem_ = nullptr;   // nie właściciel - pulę wątków posiada Engine
    // Faza szeroka (updateBroadPairs): pary ciał z przecinającymi się grubymi AABB, posortowane klucze pairKey.
    std::vector<uint64_t> broadPairs_, newPairs_, mergedPairs_;
    std::vector<BodyId> movedProxies_;   // ciała, których gruby AABB zmienił się od ostatniej detekcji
    std::vector<char> movedFlag_;        // ciało już jest w movedProxies_
    std::vector<std::pair<BodyId, BodyId>> pairWork_;   // pary do fazy wąskiej w tym podkroku
    // Równoległe części fazy szerokiej: zapytania przesuniętych ciał i przegląd listy par, worek na paczkę.
    static constexpr int kMovedChunk = 16;
    static constexpr int kReviewChunk = 2048;
    std::vector<std::vector<uint64_t>> movedPairBuckets_;
    struct ReviewBucket {
        std::vector<uint64_t> kept;
        std::vector<std::pair<BodyId, BodyId>> work;
    };
    std::vector<ReviewBucket> reviewBuckets_;
    // Faza wąska w paczkach par: worek na paczkę, scalany po kolei (wynik niezależny od liczby wątków).
    static constexpr int kPairChunk = 32;
    struct DetectBucket {
        std::vector<Manifold> manifolds;
        std::vector<ContactCache> caches;   // pamięć kolizji każdego manifoldu (nowa albo przeniesiona z poprzedniego)
        int reused = 0;                     // pary bez pełnego testu (diagnostyka)
        std::vector<BodyId> wake;
        std::vector<std::pair<BodyId, BodyId>> triggers;
    };
    std::vector<DetectBucket> pairBuckets_;
    std::vector<std::vector<Manifold>> terrainBuckets_;   // kontakty z terenem, worek na ciało
    // Równoległy solver: grupy kontaktów/przegubów po wyspach (indeksy w contacts_/joints_).
    std::vector<std::vector<int>> islandContacts_;
    std::vector<int> islandList_;
    // Kolorowanie kontaktów (ParallelSolver::Coloring): kolory po kolei, kontakty koloru równolegle.
    // Paczka 8 kontaktów jednego koloru dla solvera SIMD, układ SoA (struktura tablic): każde pole to 8 liczb, po jednej
    // na kontakt ("tor" SIMD). AVX2 liczy całą paczkę jedną instrukcją (8 x float), SSE - dwie połówki po 4.
    // Kontakty w paczce nie mają wspólnych ciał dynamicznych, więc tory liczą się niezależnie. Puste miejsca (kontakt
    // z mniej niż 4 punktami, paczka niepełna) mają zerowe masy - ich impuls wychodzi zero.
    static constexpr int kWideLanes = 8;
    struct alignas(32) WidePoint {
        float rAx[kWideLanes], rAy[kWideLanes], rAz[kWideLanes], rBx[kWideLanes], rBy[kWideLanes], rBz[kWideLanes];
        float t0x[kWideLanes], t0y[kWideLanes], t0z[kWideLanes], t1x[kWideLanes], t1y[kWideLanes], t1z[kWideLanes];
        float normalMass[kWideLanes], tangentMass0[kWideLanes], tangentMass1[kWideLanes], bias[kWideLanes];
        float normalImpulse[kWideLanes], tangentImpulse0[kWideLanes], tangentImpulse1[kWideLanes];
    };
    struct alignas(32) WideBatch {
        float nx[kWideLanes], ny[kWideLanes], nz[kWideLanes], friction[kWideLanes];
        WidePoint points[4];
        int contact[kWideLanes];                 // indeks w contacts_ (-1 = puste miejsce)
        int bodyA[kWideLanes], bodyB[kWideLanes];   // wiersz w wideBodies_; brak ciała (teren, puste miejsce) - wiersz zer na końcu
        bool writeA[kWideLanes], writeB[kWideLanes];   // zapis prędkości tylko ciałom dynamicznym (statyczne/kinematyczne tylko czytamy)
        int pointCount = 0;                      // najwięcej punktów w torach paczki
    };
    // Wiersz ciała dla solvera SIMD - jedna linia pamięci podręcznej (64 B): prędkość liniowa, 1/masa, prędkość kątowa,
    // tensor I^-1 w świecie (kolumnami). Paczka wczytuje wiersze swoich ciał całymi rejestrami i transponuje je (8 x 8
    // w AVX2, 4 x 4 w SSE) - zamiast 16 pojedynczych odczytów na ciało z dużej struktury RigidBody.
    static constexpr int kWideBodyFloats = 16;
    struct alignas(64) WideBodyRow {
        float f[kWideBodyFloats];   // 0-2 v, 3 invMass, 4-6 w, 7-15 invInertiaWorld (col0.xyz, col1.xyz, col2.xyz)
    };
    std::vector<WideBodyRow> wideBodies_;    // indeks = BodyId; ostatni wiersz - same zera (brak ciała)
    void loadWideVelocities();               // prędkości ciał dynamicznych: bodies_ -> wideBodies_
    void storeWideVelocities();              // i z powrotem (przeguby i kontakty bez koloru liczą na bodies_)
    void buildWideBatches();                 // po buildContactColors: paczki z kontaktów każdego koloru
    void solveWideBatch(WideBatch& wb, int iteration, int lanes);   // lanes: 8 = AVX2, 4 = SSE (dwie połówki)
    void solveWide(int iteration);           // jedna iteracja: kolory po kolei, paczki koloru równolegle
    void storeWideImpulses();                // sumy impulsów z paczek z powrotem do contacts_ (ciepły start, split)
    std::vector<WideBatch> wideBatches_;
    std::vector<int> wideColorStart_;        // paczki koloru c: [wideColorStart_[c], wideColorStart_[c + 1])
    std::vector<std::vector<int>> contactColors_;
    std::vector<int> serialContacts_;      // kontakty, dla których zabrakło koloru (liczone na jednym wątku)
    std::vector<uint64_t> bodyColorMask_;  // bit k - ciało ma już kontakt w kolorze k
    [[nodiscard]] bool useColoring() const;
    void buildContactColors();
    void solveColored(const std::function<void(SolverContact&)>& fn);
    int islandCount_ = 0;
    int warmStarted_ = 0;
    int cachedPairs_ = 0;
    std::vector<float> contactApproach_;   // prepareContacts: zbliżanie każdego kontaktu (zdarzenia po części równoległej)
    std::vector<int> contactWarm_;         // i liczba dopasowanych punktów ciepłego startu
    int ccdHits_ = 0;
};

// Kwaternion -> kąty Eulera w kolejności silnika (TransformComponent: R = Rz * Ry * Rx), radiany (x, y, z).
Vec3 quaternionToEuler(const Quaternion& q);

} // namespace engine3d::physics
