#ifndef CORE_PROVIDERS_RULE_PROVIDER_H
#define CORE_PROVIDERS_RULE_PROVIDER_H

#include "../../include/akshar.h"
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace akshar {

class IRuleProvider {
public:
    virtual ~IRuleProvider() = default;
    virtual std::vector<std::string> transliterate(const std::string &word, int maxCandidates) const = 0;
    virtual AksharPillarInfo status() const = 0;
    // 0 = none, 1 = native digits only, 2 = basic phonetic, 3 = full rules
    virtual uint8_t detailTier() const { return 1; }
};

std::unique_ptr<IRuleProvider> createRuleProviderForLang(const std::string &code);

} // namespace akshar

#endif // CORE_PROVIDERS_RULE_PROVIDER_H
