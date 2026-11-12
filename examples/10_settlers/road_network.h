#pragma once

#include <cstdint>
#include <unordered_map>
#include <vector>

namespace settlers {

// Czysty graf ważony: nie zna World, flag, generacji slotów ani modeli 3D.
// Transport buduje jego migawkę w kolejności dróg przypisanych do flag.
class RoadNetwork {
public:
    struct Connection {
        int destination;
        int road;
        float length;
    };
    using Graph = std::vector<std::vector<Connection>>;

    struct Distances {
        std::vector<float> dist;
        std::vector<int> prev;   // ID ostatniej drogi, nie numer poprzedniej flagi
        uint64_t version = 0;
        [[nodiscard]] bool reachable(int flag) const;
    };

    // Zastąpienie topologii unieważnia wszystkie źródła. Wyniki liczymy leniwie.
    // Kontrakt adaptera: nieujemne, skończone długości i destination w zakresie graph.
    void replaceGraph(Graph graph);
    [[nodiscard]] const Distances& from(int source) const;

private:
    [[nodiscard]] Distances calculate(int source) const;
    Graph graph_;
    uint64_t version_ = 0;
    mutable std::unordered_map<int, Distances> cache_;
};

} // namespace settlers
