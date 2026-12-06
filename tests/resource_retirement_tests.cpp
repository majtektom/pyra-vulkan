#include "render/backend/resource_retirement.h"
#include <iostream>
#include <stdexcept>

using engine3d::vk::ResourceRetirement;
void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
// Test kolejki zwalniania zasobów: zasób wolno zwolnić dopiero, gdy GPU ukończy jego wartość timeline -
// nie po liczbie klatek CPU.
int main() {
    try {
        ResourceRetirement buffer(12);
        for (int cpuFrame = 0; cpuFrame < 10000; ++cpuFrame)
            require(!buffer.ready(11), "CPU frames must not release a pending GPU buffer");
        require(buffer.ready(12), "buffer can be reused at exact completion value");
        require(ResourceRetirement(0).ready(0), "unsubmitted resources can be freed immediately");

        auto texture = ResourceRetirement::withDescriptors(20, 3);
        require(!texture.ready(20), "completed GPU work still has stale descriptors");
        texture.descriptorReplaced(2);
        texture.descriptorReplaced(0);
        require(!texture.ready(100), "one stale descriptor keeps texture alive");
        texture.descriptorReplaced(1);
        require(!texture.ready(19), "descriptor replacement must not bypass pending GPU use");
        require(texture.ready(20), "all replaced descriptors and completed submission release texture");

        auto oldSampler = ResourceRetirement::withDescriptors(30, 3);
        oldSampler.descriptorReplaced(0);
        // Kolejna podmiana tego samego indeksu nie może zresetować postępu starej wersji.
        auto nextSampler = ResourceRetirement::withDescriptors(31, 3);
        for (auto slot : {1u, 2u}) {
            oldSampler.descriptorReplaced(slot);
            nextSampler.descriptorReplaced(slot);
        }
        require(oldSampler.ready(30), "continuous reload must allow old generations to retire");
        require(!nextSampler.ready(31), "new generation still waits for descriptor slot zero");
        nextSampler.descriptorReplaced(0);
        require(nextSampler.ready(31), "new generation is independently reclaimable");
    } catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
}
