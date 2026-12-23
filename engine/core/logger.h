#pragma once

#include <string>
#include <string_view>
#include <format>
#include <iostream>
#include <fstream>
#include <memory>
#include <mutex>
#include <vector>

namespace engine3d {

enum class LogLevel {
    Trace,
    Info,
    Warn,
    Error,
    Critical
};

class LogBackend {
public:
    virtual ~LogBackend() = default;
    virtual void log(LogLevel level, std::string_view message) = 0;
};

class ConsoleBackend : public LogBackend {
public:
    void log(LogLevel level, std::string_view message) override;
};

class FileBackend : public LogBackend {
public:
    explicit FileBackend(const std::string& filename);
    void log(LogLevel level, std::string_view message) override;
private:
    std::ofstream file_;
};

class MultiBackend : public LogBackend {
public:
    void addBackend(std::shared_ptr<LogBackend> backend);
    void log(LogLevel level, std::string_view message) override;
private:
    std::vector<std::shared_ptr<LogBackend>> backends_;
};

/**
 * @brief System logowania (Logger).
 * 
 * Logger jest niezbędnym narzędziem w rozwoju silnika 3D. Pozwala na:
 * - Śledzenie błędów inicjalizacji GPU (Vulkan).
 * - Monitorowanie wydajności i ładowania zasobów.
 * - Debugowanie logiki gry bez konieczności zatrzymywania programu (breakpoints).
 * 
 * Implementacja używa wzorca Backend (Strategia):
 * Logger decyduje CO zalogować, a klasy LogBackend decydują GDZIE (konsola, plik, sieć).
 */
class Logger {
public:
    static Logger& getInstance();

    void setLevel(LogLevel level);
    void setBackend(std::unique_ptr<LogBackend> backend);
    
    // Wygodne ustawienie typowych wyjść logu
    void useConsoleBackend();
    void useFileBackend(const std::string& filename);
    void useBothBackends(const std::string& filename);

    // Wpis logu z formatowaniem jak std::format ("{} ms", x). Poniżej minimalnego poziomu nic nie robi. Napis formatu
    // sprawdza kompilator (std::format_string): zła liczba albo typ argumentów to błąd budowania, nie zepsuty wpis w grze.
    template<typename... Args>
    void log(LogLevel level, std::format_string<Args...> fmt, Args&&... args) {
        if (level < minLevel_) return;
        const std::string message = std::format(fmt, std::forward<Args>(args)...);
        std::lock_guard<std::mutex> lock(mutex_);
        remember(message);
        if (backend_) backend_->log(level, message);
    }

    template<typename... Args> void trace(std::format_string<Args...> fmt, Args&&... args) { log(LogLevel::Trace, fmt, std::forward<Args>(args)...); }
    template<typename... Args> void info(std::format_string<Args...> fmt, Args&&... args) { log(LogLevel::Info, fmt, std::forward<Args>(args)...); }
    template<typename... Args> void warn(std::format_string<Args...> fmt, Args&&... args) { log(LogLevel::Warn, fmt, std::forward<Args>(args)...); }
    template<typename... Args> void error(std::format_string<Args...> fmt, Args&&... args) { log(LogLevel::Error, fmt, std::forward<Args>(args)...); }
    template<typename... Args> void critical(std::format_string<Args...> fmt, Args&&... args) { log(LogLevel::Critical, fmt, std::forward<Args>(args)...); }

    // Ostatnie wpisy logu do raportu awarii (crash_handler): stała tablica, zapis do deskryptora pliku bez alokacji.
    static void writeRecentLines(int fd);

private:
    static void remember(std::string_view message);
    Logger();
    LogLevel minLevel_ = LogLevel::Info;
    std::unique_ptr<LogBackend> backend_;
    std::mutex mutex_;
};

} // namespace engine3d

#define LOG_TRACE(...)   ::engine3d::Logger::getInstance().trace(__VA_ARGS__)
#define LOG_INFO(...)    ::engine3d::Logger::getInstance().info(__VA_ARGS__)
#define LOG_WARN(...)    ::engine3d::Logger::getInstance().warn(__VA_ARGS__)
#define LOG_ERROR(...)   ::engine3d::Logger::getInstance().error(__VA_ARGS__)
#define LOG_CRITICAL(...) ::engine3d::Logger::getInstance().critical(__VA_ARGS__)
