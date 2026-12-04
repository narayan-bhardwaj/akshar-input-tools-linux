#ifndef CORE_LANGUAGES_H
#define CORE_LANGUAGES_H

#include "../include/akshar.h"
#include <string>

namespace akshar {

std::string normalizeLangId(const std::string &lang);
const AksharLanguage* getLanguages(size_t *count);
bool isAllAscii(const std::string &s);
bool isDisallowedAsciiCandidate(const std::string &s);

}

#endif // CORE_LANGUAGES_H
