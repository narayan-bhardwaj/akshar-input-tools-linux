#ifndef CORE_LANGUAGES_H
#define CORE_LANGUAGES_H

#include "../include/akshar.h"
#include <string>

namespace akshar {

std::string normalizeLangId(const std::string &lang);
std::string stripLangSubtag(const std::string &lang);
const AksharLanguage* findLanguageByCode(const std::string &code);
bool supportsGoogleInputTools(const std::string &code);
const AksharLanguage* getLanguages(size_t *count);
bool isAllAscii(const std::string &s);
bool isDisallowedAsciiCandidate(const std::string &s);

}

#endif // CORE_LANGUAGES_H
