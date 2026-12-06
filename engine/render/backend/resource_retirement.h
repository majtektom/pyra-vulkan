#pragma once

#include <cassert>
#include <cstdint>

namespace engine3d::vk {

// Wartość ostatniego zgłoszenia, które mogło użyć zasobu. Tekstury dodatkowo
// czekają na podmianę deskryptorów: stara wersja nie może wrócić do przyszłego submit.
class ResourceRetirement {
public:
    explicit ResourceRetirement(uint64_t completionValue) : completionValue_(completionValue) {}

    // Zasób czytany przez deskryptory: oprócz wartości timeline czekamy, aż każdy z `slotCount` slotów klatki dostanie
    // nowy deskryptor (bit na slot - 1 = jeszcze wskazuje stary zasób).
    static ResourceRetirement withDescriptors(uint64_t completionValue, uint32_t slotCount) {
        assert(slotCount < 32);
        ResourceRetirement retirement(completionValue);
        retirement.descriptorSlots_ = (uint32_t{1} << slotCount) - 1;
        return retirement;
    }

    // Slot klatki zapisał już nowy deskryptor - zdejmujemy jego bit.
    void descriptorReplaced(uint32_t slot) {
        assert(slot < 32);
        descriptorSlots_ &= ~(uint32_t{1} << slot);
    }

    [[nodiscard]] bool ready(uint64_t completedValue) const {
        return descriptorSlots_ == 0 && completionValue_ <= completedValue;
    }

private:
    uint64_t completionValue_;
    uint32_t descriptorSlots_ = 0;
};

} // namespace engine3d::vk
