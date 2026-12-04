#include "languages.h"
#include <cctype>
#include <vector>

namespace akshar {

static const AksharLanguage SUPPORTED_LANGUAGES[] = {
    {"hi-t-i0-und", "hi", "Hindi (हिंदी)"},
    {"mr-t-i0-und", "mr", "Marathi (मराठी)"},
    {"gu-t-i0-und", "gu", "Gujarati (ગુજરાતી)"},
    {"bn-t-i0-und", "bn", "Bengali (বাংলা)"},
    {"pa-t-i0-und", "pa", "Punjabi (ਪੰਜਾਬੀ)"},
    {"ta-t-i0-und", "ta", "Tamil (தமிழ்)"},
    {"te-t-i0-und", "te", "Telugu (తెలుగు)"},
    {"kn-t-i0-und", "kn", "Kannada (ಕನ್ನಡ)"},
    {"ml-t-i0-und", "ml", "Malayalam (മലയാളം)"},
    {"ur-t-i0-und", "ur", "Urdu (اردو)"},
    {"ne-t-i0-und", "ne", "Nepali (नेपाली)"},
    {"sa-t-i0-und", "sa", "Sanskrit (संस्कृतम्)"},
    {"or-t-i0-und", "or", "Odia (ଓଡ଼ିଆ)"}
};

static const size_t NUM_SUPPORTED_LANGUAGES = sizeof(SUPPORTED_LANGUAGES) / sizeof(SUPPORTED_LANGUAGES[0]);

std::string normalizeLangId(const std::string &lang) {
    if (lang.find("-t-i0-und") != std::string::npos) {
        return lang;
    }
    for (size_t i = 0; i < NUM_SUPPORTED_LANGUAGES; ++i) {
        if (lang == SUPPORTED_LANGUAGES[i].code) {
            return SUPPORTED_LANGUAGES[i].id;
        }
    }
    return lang + "-t-i0-und";
}

const AksharLanguage* getLanguages(size_t *count) {
    if (count) *count = NUM_SUPPORTED_LANGUAGES;
    return SUPPORTED_LANGUAGES;
}

bool isAllAscii(const std::string &s) {
    for (unsigned char c : s) {
        if (c >= 0x80) return false;
    }
    return true;
}

bool isDisallowedAsciiCandidate(const std::string &s) {
    if (s.empty()) return true;
    bool allDigits = true;
    for (unsigned char c : s) {
        if (c >= 0x80) return false;
        if (!std::isdigit(c)) allDigits = false;
    }
    return !allDigits;
}

} // namespace akshar
