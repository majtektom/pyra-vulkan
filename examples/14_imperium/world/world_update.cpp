// Krok symulacji (stały 0,1 s), ruch po trasach, komunikaty, skrót stanu i bilans towarów.
#include <algorithm>
#include <cmath>
#include <cstring>

#include "world/imp_world.h"

namespace imperium {

// Jeden krok: przeliczenia po zmianach mapy, zadania co sekundę (zlecenia, ludzie do pracy, potrzeby,
// kultura, epoki), co pół sekundy transport, w każdym kroku budynki, wzrost roślin i ruch ludzi.
void World::step() {
    gameTime += kTick;
    ++tickCount;
    if (networksDirty_) rebuildNetworks();
    if (territoryDirty_) recomputeTerritory();
    slowTimer_ += kTick;
    const bool slow = slowTimer_ >= 1.0f - 1e-4f;
    if (slow) slowTimer_ = 0.0f;
    for (int f = 0; f < kFactionCount; ++f) {
        if (slow) {
            createOrders(f);
            assignWorkers(f);      // najpierw praca i budowa, tragarze z tego, co zostanie
            manageCarriers(f);
            updatePopulation(f);
            updateScience(f);
            checkEpoch(f);
        }
        if (tickCount % 5 == 0) updateTransport(f);
    }
    growNodes();
    for (size_t i = 0; i < buildings.size(); ++i) {
        if (buildings[i].alive) updateBuilding(static_cast<int>(i));
    }
    for (size_t i = 0; i < people.size(); ++i) {
        Person& p = people[i];
        if (!p.alive) continue;
        if (p.role == Role::Carrier) updateCarrier(p, static_cast<int>(i));
        else updateWorker(p, static_cast<int>(i));
    }
}

// Marsz wzdłuż trasy z prędkością (m/s). true = trasa skończona (osoba stoi w ostatnim punkcie).
bool World::walk(Person& p, float speed) {
    float budget = speed * kTick;
    while (budget > 0.0f && p.pathIndex < p.path.size()) {
        const Vec3 target = p.path[p.pathIndex];
        Vec3 d = target - p.pos;
        d.y = 0.0f;
        const float len = engine3d::length(d);
        if (len <= budget) {
            p.pos = target;
            budget -= len;
            ++p.pathIndex;
        } else {
            p.pos = p.pos + d * (budget / len);
            p.yaw = std::atan2(d.x, d.z);
            budget = 0.0f;
        }
    }
    p.pos.y = heightAt(p.pos.x, p.pos.z);
    return p.pathIndex >= p.path.size();
}

// Trasa na przełaj (jeden odcinek) - pracownicy i budowniczy chodzą po terenie, nie tylko po drogach.
void World::setStraightPath(Person& p, Vec3 to) {
    p.path.clear();
    p.path.push_back(to);
    p.pathIndex = 0;
    p.onRoad = false;
}

// Komunikat dla gracza (aplikacja go pokaże) - komunikaty rywala trafiają tylko do logu AI.
void World::pushMessage(int faction, std::string text, MsgKind kind) {
    messages.push_back({std::move(text), kind, gameTime, faction});
}

// Ile sztuk towaru ma frakcja łącznie: magazyny, flagi, niesione, wejścia budynków, dowiezione materiały.
// Testy niezmienników: towar nie znika i nie mnoży się w transporcie.
int World::totalGoods(int faction, Good g) const {
    int n = 0;
    for (const Building& b : buildings) {
        if (!b.alive || b.faction != faction) continue;
        n += b.stock[g] + b.input[g] + b.delivered[g];
    }
    for (const Flag& f : flags) {
        if (!f.alive || f.faction != faction) continue;
        for (Good x : f.goods) n += x == g ? 1 : 0;
    }
    for (const Person& p : people) {
        // Tylko tragarze: plon niesiony przez drwala / rolnika liczy się jako wyprodukowany dopiero na fladze.
        if (p.alive && p.faction == faction && p.role == Role::Carrier && p.carry == g) n += p.carryCount;
    }
    // Towar zlecenia zdjęty z magazynu, ale jeszcze nie podniesiony przez tragarza.
    for (const Order& o : orders) {
        if (o.alive && o.faction == faction && o.good == g && o.funded && !o.picked && o.sourceStore >= 0) n += o.amount;
    }
    return n;
}

// Skrót FNV-1a stanu (pozycje ludzi, budynki, flagi, zapasy, frakcje). Ta sama partia z tymi samymi
// poleceniami musi dać ten sam skrót - test determinizmu.
uint64_t World::stateHash() const {
    uint64_t h = 1469598103934665603ull;
    auto mix = [&](const void* data, size_t size) {
        const auto* bytes = static_cast<const unsigned char*>(data);
        for (size_t i = 0; i < size; ++i) {
            h ^= bytes[i];
            h *= 1099511628211ull;
        }
    };
    auto mixInt = [&](int v) { mix(&v, sizeof(v)); };
    auto mixF = [&](float v) {
        const int q = static_cast<int>(std::lround(v * 100.0f));
        mixInt(q);
    };
    mixInt(static_cast<int>(tickCount));
    for (const Person& p : people) {
        mixInt(p.alive);
        if (!p.alive) continue;
        mixF(p.pos.x);
        mixF(p.pos.z);
        mixInt(static_cast<int>(p.state));
        mixInt(static_cast<int>(p.carry));
    }
    for (const Building& b : buildings) {
        mixInt(b.alive);
        mixInt(static_cast<int>(b.type));
        mixF(b.progress);
        mixInt(b.residents);
        for (int v : b.stock.v) mixInt(v);
        for (int v : b.input.v) mixInt(v);
    }
    for (const Flag& f : flags) {
        mixInt(f.alive);
        mixInt(static_cast<int>(f.goods.size()));
    }
    for (const FactionState& fs : factions) {
        mixInt(fs.epoch);
        mixF(fs.culture);
        for (bool r : fs.researched) mixInt(r);
    }
    return h;
}

} // namespace imperium
