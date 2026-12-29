#pragma once

#include <cstdint>
#include <string>

namespace mcl::i18n {

enum class Lang {
    Ru,
    En
};

inline Lang& CurrentLangStorage() noexcept {
    static Lang lang = Lang::Ru;
    return lang;
}

inline Lang GetLang() noexcept {
    return CurrentLangStorage();
}

inline bool IsEn() noexcept {
    return CurrentLangStorage() == Lang::En;
}

inline void SetLang(Lang l) noexcept {
    CurrentLangStorage() = l;
}

inline void SetLangCode(const std::string& code) noexcept {
    CurrentLangStorage() = (code == "en" || code == "EN") ? Lang::En : Lang::Ru;
}

inline const char* GetLangCode() noexcept {
    return IsEn() ? "en" : "ru";
}

inline const char* Tr(const char* ru, const char* en) noexcept {
    return IsEn() ? en : ru;
}

inline std::string FormatDurationLocalized(uint64_t totalSeconds) {
    const uint64_t hours = totalSeconds / 3600ULL;
    const uint64_t minutes = (totalSeconds % 3600ULL) / 60ULL;
    const uint64_t seconds = totalSeconds % 60ULL;
    if (IsEn()) {
        if (hours > 0) return std::to_string(hours) + "h " + std::to_string(minutes) + "m";
        if (minutes > 0) return std::to_string(minutes) + "m";
        return std::to_string(seconds) + "s";
    }
    if (hours > 0) return std::to_string(hours) + " ч. " + std::to_string(minutes) + " мин.";
    if (minutes > 0) return std::to_string(minutes) + " мин.";
    return std::to_string(seconds) + " сек.";
}

} // namespace mcl::i18n
