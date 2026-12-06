#include "logger.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstring>
#include <unistd.h>
#include <iomanip>
#include <sstream>

namespace engine::core {

namespace {
    // Pierścień ostatnich wpisów logu (raport awarii). Bez std::string - odczyt w obsłudze sygnału nie może alokować.
    constexpr int kRecentLines = 64;
    constexpr int kRecentLineSize = 240;
    char g_recent[kRecentLines][kRecentLineSize] = {};
    std::atomic<unsigned> g_recentNext{0};
}

// Ostatnie wpisy logu w buforze kołowym o stałym rozmiarze (bez alokacji) - raport awarii wypisze je z obsługi
// sygnału, gdzie nie wolno używać malloc.
void Logger::remember(std::string_view message) {
    const unsigned slot = g_recentNext.fetch_add(1, std::memory_order_relaxed) % kRecentLines;
    const size_t n = std::min(message.size(), static_cast<size_t>(kRecentLineSize - 1));
    std::memcpy(g_recent[slot], message.data(), n);
    g_recent[slot][n] = '\0';
}

void Logger::writeRecentLines(int fd) {
    const unsigned next = g_recentNext.load(std::memory_order_relaxed);
    const unsigned count = next < kRecentLines ? next : kRecentLines;
    for (unsigned k = next - count; k != next; ++k) {
        const char* line = g_recent[k % kRecentLines];
        const ssize_t written = ::write(fd, line, std::strlen(line));
        (void)written;
        const ssize_t nl = ::write(fd, "\n", 1);
        (void)nl;
    }
}

namespace {
    // Nazwa poziomu logu do wypisania w nawiasie.
    std::string levelToString(LogLevel level) {
        switch (level) {
            case LogLevel::Trace:    return "TRACE";
            case LogLevel::Info:     return "INFO";
            case LogLevel::Warn:     return "WARN";
            case LogLevel::Error:    return "ERROR";
            case LogLevel::Critical: return "CRITICAL";
            default:                 return "UNKNOWN";
        }
    }

    // Data i godzina z milisekundami - do porównywania, co działo się w tej samej chwili.
    std::string getTimestamp() {
        // Pobieranie aktualnego czasu systemowego z wysoką precyzją (milisekundy).
        // W silnikach graficznych precyzyjny czas jest kluczowy do analizy opóźnień (latency).
        auto now = std::chrono::system_clock::now();
        auto time = std::chrono::system_clock::to_time_t(now);
        auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()) % 1000;
        
        std::stringstream ss;
        ss << std::put_time(std::localtime(&time), "%Y-%m-%d %H:%M:%S")
           << '.' << std::setfill('0') << std::setw(3) << ms.count();
        return ss.str();
    }

    /**
     * @brief Formatuje linię logu.
     * Standaryzacja formatu ułatwia późniejsze parsowanie logów przez zewnętrzne narzędzia.
     */
    std::string formatLog(LogLevel level, std::string_view message) {
        return std::format("[{}] [{}] {}\n", getTimestamp(), levelToString(level), message);
    }
}

// Wypisanie na konsolę: błędy na stderr, reszta na stdout.
void ConsoleBackend::log(LogLevel level, std::string_view message) {
    // Rozdzielenie strumieni: błędy trafiają na stderr, zwykłe info na stdout.
    // Pozwala to systemowi operacyjnemu na odpowiednie przekierowanie potoków.
    if (level >= LogLevel::Error) {
        std::cerr << formatLog(level, message) << std::flush;
    } else {
        std::cout << formatLog(level, message) << std::flush;
    }
}

// Log do pliku (dopisywany na końcu - kolejne uruchomienia nie kasują poprzednich).
FileBackend::FileBackend(const std::string& filename) {
    // Otwieranie pliku w trybie 'app' (append) zapewnia, że nowe logi 
    // nie nadpisują poprzedniej sesji silnika.
    file_.open(filename, std::ios::app);
}

// Zapis wpisu do pliku (od razu flush - przy awarii nic nie zginie w buforze).
void FileBackend::log(LogLevel level, std::string_view message) {
    if (file_.is_open()) {
        file_ << formatLog(level, message) << std::flush;
    }
}

void MultiBackend::addBackend(std::shared_ptr<LogBackend> backend) {
    backends_.push_back(std::move(backend));
}

// Ten sam wpis do wszystkich wyjść (konsola + plik).
void MultiBackend::log(LogLevel level, std::string_view message) {
    for (auto& backend : backends_) {
        backend->log(level, message);
    }
}

Logger::Logger() {
    backend_ = std::make_unique<ConsoleBackend>();
}

// Jeden wspólny logger (singleton) - makra LOG_INFO/WARN/ERROR piszą przez niego.
Logger& Logger::getInstance() {
    static Logger instance;
    return instance;
}

void Logger::setLevel(LogLevel level) {
    minLevel_ = level;
}

// Podmiana wyjścia logu (pod muteksem - inny wątek może właśnie pisać).
void Logger::setBackend(std::unique_ptr<LogBackend> backend) {
    std::lock_guard<std::mutex> lock(mutex_);
    backend_ = std::move(backend);
}

void Logger::useConsoleBackend() {
    setBackend(std::make_unique<ConsoleBackend>());
}

void Logger::useFileBackend(const std::string& filename) {
    setBackend(std::make_unique<FileBackend>(filename));
}

// Log jednocześnie na konsolę i do pliku.
void Logger::useBothBackends(const std::string& filename) {
    auto multi = std::make_unique<MultiBackend>();
    multi->addBackend(std::make_shared<ConsoleBackend>());
    multi->addBackend(std::make_shared<FileBackend>(filename));
    setBackend(std::move(multi));
}

} // namespace engine::core
