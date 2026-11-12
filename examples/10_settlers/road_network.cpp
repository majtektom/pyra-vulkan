#include "road_network.h"

#include <functional>
#include <queue>
#include <utility>

namespace settlers {
namespace {
constexpr float kUnreachableDistance = 1e9f;
constexpr float kReachableDistanceLimit = 1e8f;
}

bool RoadNetwork::Distances::reachable(int flag) const {
    return flag >= 0 && static_cast<size_t>(flag) < dist.size() && dist[flag] < kReachableDistanceLimit;
}

void RoadNetwork::replaceGraph(Graph graph) {
    graph_ = std::move(graph);
    ++version_;
}

const RoadNetwork::Distances& RoadNetwork::from(int source) const {
    auto& result = cache_[source];
    if (result.version != version_ || result.dist.size() != graph_.size()) result = calculate(source);
    return result;
}

RoadNetwork::Distances RoadNetwork::calculate(int source) const {
    Distances result;
    result.version = version_;
    result.dist.assign(graph_.size(), kUnreachableDistance);
    result.prev.assign(graph_.size(), -1);
    if (source < 0 || static_cast<size_t>(source) >= graph_.size()) return result;

    using Candidate = std::pair<float, int>;
    std::priority_queue<Candidate, std::vector<Candidate>, std::greater<Candidate>> open;
    result.dist[source] = 0.0f;
    open.push({0.0f, source});
    while (!open.empty()) {
        const auto [distance, current] = open.top();
        open.pop();
        if (distance > result.dist[current]) continue;   // starsza, gorsza propozycja
        for (const Connection& connection : graph_[current]) {
            const float nextDistance = distance + connection.length;
            if (nextDistance >= result.dist[connection.destination]) continue;
            result.dist[connection.destination] = nextDistance;
            result.prev[connection.destination] = connection.road;
            open.push({nextDistance, connection.destination});
        }
    }
    return result;
}
} // namespace settlers
