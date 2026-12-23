#pragma once

/**
 * hdr_luminance.h - jak jasno świecić na ekranie HDR: ile nitów ma biel papieru (1,0 sceny i GUI), a ile najjaśniejszy
 * punkt obrazu. Same liczby, bez Vulkana i okna (test: tests/core_utility_tests.cpp).
 *
 * Obie wartości można ustalić na stałe (gra albo ENGINE_HDR_PEAK / ENGINE_HDR_PAPER_WHITE). Bez tego wynikają z ekranu,
 * a dokładniej z jego zapasu jasności - ile razy jaśniej od zwykłej bieli potrafi teraz zaświecić.
 */
#include "core/env.h"

#include <algorithm>
#include <optional>

namespace engine3d {

// Stan ekranu z oknem w tej klatce.
struct HdrDisplay {
    bool outputActive = false;   // obraz idzie na ekran jako HDR (swapchain scRGB albo HDR10)
    bool windowHdr = false;      // system włączył HDR na ekranie z oknem
    float headroom = 1.0f;       // zapas jasności ekranu (SDL3 pyta kompozytor)
};

class HdrLuminance {
public:
    // Biel odniesienia: sterownik opisuje obraz kompozytorowi względem niej, a ten mapuje ją na systemową jasność SDR.
    static constexpr float kReferenceWhiteNits = 203.0f;
    // Poniżej takiego zapasu ekran tylko udaje HDR.
    static constexpr float kSmallHeadroom = 1.5f;

    // Zmienne środowiskowe wygrywają z ustawieniem gry (set).
    void readEnvironment() {
        if (const std::optional<float> nits = env::number("ENGINE_HDR_PEAK")) fixedPeak_ = nits;
        if (const std::optional<float> nits = env::number("ENGINE_HDR_PAPER_WHITE")) fixedPaperWhite_ = nits;
    }

    // Wartości na stałe; <= 0 - bez zmiany.
    void set(float peakNits, float paperWhiteNits) {
        if (peakNits > 0.0f && !env::isSet("ENGINE_HDR_PEAK")) fixedPeak_ = peakNits;
        if (paperWhiteNits > 0.0f && !env::isSet("ENGINE_HDR_PAPER_WHITE")) fixedPaperWhite_ = paperWhiteNits;
    }

    // Biel papieru: domyślnie trochę jaśniejsza od odniesienia, żeby HDR było wyraźnie jaśniejsze od SDR. Na ekranie
    // z małym zapasem wracamy do odniesienia - inaczej cały obraz byłby przepalony, a i tak nie ma gdzie rozłożyć
    // jasnych miejsc.
    [[nodiscard]] float paperWhiteNits(const HdrDisplay& display) const {
        if (fixedPaperWhite_) return std::min(*fixedPaperWhite_, fixedPeak_.value_or(*fixedPaperWhite_));
        const bool small = display.outputActive && display.windowHdr && display.headroom < kSmallHeadroom;
        return small ? kReferenceWhiteNits : std::min(kDefaultPaperWhiteNits, fixedPeak_.value_or(kDefaultPaperWhiteNits));
    }

    // Szczyt: odniesienie x zapas ekranu. NIE zależy od bieli papieru - jej podniesienie rozjaśnia obraz, ale nie
    // rozciąga zakresu ponad możliwości ekranu.
    [[nodiscard]] float peakNits(const HdrDisplay& display) const {
        if (fixedPeak_) return *fixedPeak_;
        if (!display.windowHdr) return paperWhiteNits(display);
        return kReferenceWhiteNits * std::max(1.0f, display.headroom);
    }

private:
    static constexpr float kDefaultPaperWhiteNits = 260.0f;
    std::optional<float> fixedPeak_;
    std::optional<float> fixedPaperWhite_;
};

}  // namespace engine3d
