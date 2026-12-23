#ifndef CORE_RULES_GOM_RULES_H
#define CORE_RULES_GOM_RULES_H

#include <string>
#include <vector>

namespace akshar::rules {

/**
 * Konkani ("gom") rules — native digit mapping (0-9).
 */
std::vector<std::string> transliterateKonkani(const std::string &word, int maxCandidates = 5);

} // namespace akshar::rules

#endif // CORE_RULES_GOM_RULES_H
