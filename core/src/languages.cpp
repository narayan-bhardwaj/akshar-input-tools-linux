/**
 * Supported language registry and Google Input Tools ID normalization helpers.
 * Keep this 24-language table in exact parity with src/languages.py.
 */
#include "languages.h"
#include <cctype>

namespace akshar {

static const AksharLanguage SUPPORTED_LANGUAGES[] = {
    {"hi-t-i0-und",  "hi",  "Hindi (हिंदी)"},
    {"as-t-i0-und",  "as",  "Assamese (অসমীয়া)"},
    {"bn-t-i0-und",  "bn",  "Bengali (বাংলা)"},
    {"brx-t-i0-und", "brx", "Bodo (बड़ो)"},
    {"doi-t-i0-und", "doi", "Dogri (डोगरी)"},
    {"en-t-i0-und",  "en",  "English (English)"},
    {"gu-t-i0-und",  "gu",  "Gujarati (ગુજરાતી)"},
    {"kn-t-i0-und",  "kn",  "Kannada (ಕನ್ನಡ)"},
    {"ks-t-i0-und",  "ks",  "Kashmiri (کٲشُر)"},
    {"gom-t-i0-und", "gom", "Konkani (कोंकणी)"},
    {"mai-t-i0-und", "mai", "Maithili (मैथिली)"},
    {"ml-t-i0-und",  "ml",  "Malayalam (മലയാളം)"},
    {"mni-t-i0-und", "mni", "Manipuri / Meitei (মৈতৈলোন্)"},
    {"mr-t-i0-und",  "mr",  "Marathi (मराठी)"},
    {"ne-t-i0-und",  "ne",  "Nepali (नेपाली)"},
    {"or-t-i0-und",  "or",  "Odia (ଓଡ଼ିଆ)"},
    {"pa-t-i0-und",  "pa",  "Punjabi (ਪੰਜਾਬੀ)"},
    {"sa-t-i0-und",  "sa",  "Sanskrit (संस्कृतम्)"},
    {"sat-t-i0-und", "sat", "Santali (ᱥᱟᱱᱛᱟᱲᱤ)"},
    {"sd-t-i0-und",  "sd",  "Sindhi (سنڌي)"},
    {"si-t-i0-und",  "si",  "Sinhala (සිංහල)"},
    {"ta-t-i0-und",  "ta",  "Tamil (தமிழ்)"},
    {"te-t-i0-und",  "te",  "Telugu (తెలుగు)"},
    {"ur-t-i0-und",  "ur",  "Urdu (اردو)"}
};

static const size_t NUM_SUPPORTED_LANGUAGES = sizeof(SUPPORTED_LANGUAGES) / sizeof(SUPPORTED_LANGUAGES[0]);

std::string normalizeLangId(const std::string &lang) {
    if (lang.empty()) {
        return "";
    }
    std::string lower = lang;
    for (char &c : lower) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    static const std::string kSuffix = "-t-i0-und";
    if (lower.size() > kSuffix.size() &&
        lower.compare(lower.size() - kSuffix.size(), kSuffix.size(), kSuffix) == 0) {
        return lower;
    }
    std::string clean = stripLangSubtag(lower);
    for (size_t i = 0; i < NUM_SUPPORTED_LANGUAGES; ++i) {
        if (clean == SUPPORTED_LANGUAGES[i].code) {
            return SUPPORTED_LANGUAGES[i].id;
        }
    }
    return lower + "-t-i0-und";
}

std::string stripLangSubtag(const std::string &lang) {
    std::string cleanLang = lang;
    size_t dash = cleanLang.find('-');
    if (dash != std::string::npos) {
        cleanLang = cleanLang.substr(0, dash);
    }
    for (char &c : cleanLang) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return cleanLang;
}

const AksharLanguage* findLanguageByCode(const std::string &code) {
    std::string clean = stripLangSubtag(code);
    if (clean.empty()) return nullptr;
    for (size_t i = 0; i < NUM_SUPPORTED_LANGUAGES; ++i) {
        if (clean == SUPPORTED_LANGUAGES[i].code) {
            return &SUPPORTED_LANGUAGES[i];
        }
    }
    return nullptr;
}

bool supportsGoogleInputTools(const std::string &code) {
    std::string clean = stripLangSubtag(code);
    return clean == "hi" || clean == "mr" || clean == "gu" || clean == "bn" ||
           clean == "pa" || clean == "ta" || clean == "te" || clean == "kn" ||
           clean == "ml" || clean == "ur" || clean == "ne" || clean == "sa" ||
           clean == "or";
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
