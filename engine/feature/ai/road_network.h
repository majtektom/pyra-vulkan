#pragma once
/**
 * road_network.h - ważony graf dróg z pamięcią wyników Dijkstry.
 *
 * Do czego służy:
 * gry logistyczne (RTS, osadnicy) pytają często "jaka jest najkrótsza trasa z flagi A
 * do B". RoadNetwork nie zna świata, flag, Entity ani renderera - dostaje tylko graf:
 * wierzchołek = węzeł (np. flaga), krawędź = odcinek z długością i identyfikatorem.
 *
 * Jak działa:
 * replaceGraph() podmienia topologię i unieważnia cache. from(source) liczy Dijkstrę
 * leniwie, zapamiętuje odległości i poprzednią krawędź, więc powtarzane zapytania są tanie.
 * Implementacja jest nagłówkowa (bez zależności od Vulkan/SDL), żeby mogły jej używać
 * także lekkie testy logiki bez okna.
 */
#include <cstdint>
#include <functional>
#include <queue>
#include <unordered_map>
#include <utility>
#include <vector>

namespace engine3d {

class RoadNetwork {
public:
    struct Connection {
        int destination;
        int road;        // identyfikator odcinka (do odtworzenia trasy), -1 gdy niepotrzebny
        float length;    // nieujemna, skończona długość
    };
    using Graph = std::vector<std::vector<Connection>>;

    struct Distances {
        std::vector<float> dist;
        std::vector<int> prev;   // identyfikator ostatniej krawędzi (nie indeks poprzedniego wierzchołka)
        uint64_t version = 0;
        [[nodiscard]] bool reachable(int node) const {
            return node >= 0 && static_cast<size_t>(node) < dist.size() && dist[static_cast<size_t>(node)] < kReachableDistance;
        }
    };

    // Nowy graf dróg; wersja +1 unieważnia zapamiętane odległości (liczone od nowa przy pierwszym pytaniu).
    void replaceGraph(Graph graph) {
        graph_ = std::move(graph);
        ++version_;
    }

    // Odległości od węzła `source` do wszystkich innych - z pamięci, gdy graf się nie zmienił, inaczej liczone.
    [[nodiscard]] const Distances& from(int source) const {
        auto& result = cache_[source];
        if (result.version != version_ || result.dist.size() != graph_.size()) result = calculate(source);
        return result;
    }

private:
    static constexpr float kUnreachableDistance = 1e9f;
    static constexpr float kReachableDistance = 1e8f;

    // Algorytm Dijkstry: kolejka priorytetowa węzłów wg odległości; zdejmujemy najbliższy i poprawiamy odległości
    // jego sąsiadów. `prev[węzeł]` = droga, którą do niego dotarliśmy - z niej odtwarza się trasę od końca.
    [[nodiscard]] Distances calculate(int source) const {
        Distances result;
        result.version = version_;
        result.dist.assign(graph_.size(), kUnreachableDistance);
        result.prev.assign(graph_.size(), -1);
        if (source < 0 || static_cast<size_t>(source) >= graph_.size()) return result;

        using Candidate = std::pair<float, int>;
        std::priority_queue<Candidate, std::vector<Candidate>, std::greater<Candidate>> open;
        result.dist[static_cast<size_t>(source)] = 0.0f;
        open.push({0.0f, source});
        while (!open.empty()) {
            const auto [distance, current] = open.top();
            open.pop();
            if (distance > result.dist[static_cast<size_t>(current)]) continue;   // nieaktualna propozycja
            for (const Connection& edge : graph_[static_cast<size_t>(current)]) {
                if (edge.destination < 0 || static_cast<size_t>(edge.destination) >= graph_.size()) continue;
                const float nextDistance = distance + edge.length;
                if (nextDistance >= result.dist[static_cast<size_t>(edge.destination)]) continue;
                result.dist[static_cast<size_t>(edge.destination)] = nextDistance;
                result.prev[static_cast<size_t>(edge.destination)] = edge.road;
                open.push({nextDistance, edge.destination});
            }
        }
        return result;
    }

    Graph graph_;
    uint64_t version_ = 0;
    mutable std::unordered_map<int, Distances> cache_;
};

} // namespace engine3d
