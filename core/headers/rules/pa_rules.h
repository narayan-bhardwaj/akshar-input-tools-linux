#ifndef CORE_RULES_PA_RULES_H
#define CORE_RULES_PA_RULES_H

#include <string>
#include <vector>

namespace akshar::rules {

/**
 * Punjabi ("pa") rules — native digit mapping (0-9).
 */
std::vector<std::string> transliteratePunjabi(const std::string &word, int maxCandidates = 5);

} // namespace akshar::rules

#endif // CORE_RULES_PA_RULES_H
