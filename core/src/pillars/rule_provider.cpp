/**
 * Pillar 1 factory mapping each language code to its isolated rule provider.
 * `hi` uses full phonetic rules (tier 3); 22 other Indic/Sinhala languages map
 * native digits (tier 1); `en` returns nullptr because Roman script needs no rules.
 */
#include "pillars/rule_provider.h"
#include "languages.h"
#include "rules/as_rules.h"
#include "rules/bn_rules.h"
#include "rules/brx_rules.h"
#include "rules/doi_rules.h"
#include "rules/gom_rules.h"
#include "rules/gu_rules.h"
#include "rules/hi_rules.h"
#include "rules/kn_rules.h"
#include "rules/ks_rules.h"
#include "rules/mai_rules.h"
#include "rules/ml_rules.h"
#include "rules/mni_rules.h"
#include "rules/mr_rules.h"
#include "rules/ne_rules.h"
#include "rules/or_rules.h"
#include "rules/pa_rules.h"
#include "rules/sa_rules.h"
#include "rules/sat_rules.h"
#include "rules/sd_rules.h"
#include "rules/si_rules.h"
#include "rules/ta_rules.h"
#include "rules/te_rules.h"
#include "rules/ur_rules.h"

namespace akshar {

namespace {

using RuleFn = std::vector<std::string> (*)(const std::string &, int);

class FunctionRuleProvider final : public IRuleProvider {
public:
    FunctionRuleProvider(RuleFn fn, AksharPillarInfo info, uint8_t tier = 1)
        : fn_(fn), info_(info), tier_(tier) {}

    std::vector<std::string> transliterate(const std::string &word, int maxCandidates) const override {
        return fn_(word, maxCandidates);
    }

    AksharPillarInfo status() const override {
        return info_;
    }

    uint8_t detailTier() const override {
        return tier_;
    }

private:
    RuleFn fn_;
    AksharPillarInfo info_;
    uint8_t tier_;
};

} // namespace

std::unique_ptr<IRuleProvider> createRuleProviderForLang(const std::string &code) {
    std::string clean = stripLangSubtag(code);
    if (clean == "hi") {
        return std::make_unique<FunctionRuleProvider>(
            &rules::transliterateHindi,
            AksharPillarInfo{AKSHAR_PILLAR_READY, "Dedicated Hindi rules (hi_rules.cpp)"},
            3);
    }
    if (clean == "as") return std::make_unique<FunctionRuleProvider>(&rules::transliterateAssamese, AksharPillarInfo{AKSHAR_PILLAR_BASIC, "Native digits only (as_rules.cpp)"});
    if (clean == "bn") return std::make_unique<FunctionRuleProvider>(&rules::transliterateBengali, AksharPillarInfo{AKSHAR_PILLAR_BASIC, "Native digits only (bn_rules.cpp)"});
    if (clean == "brx") return std::make_unique<FunctionRuleProvider>(&rules::transliterateBodo, AksharPillarInfo{AKSHAR_PILLAR_BASIC, "Native digits only (brx_rules.cpp)"});
    if (clean == "doi") return std::make_unique<FunctionRuleProvider>(&rules::transliterateDogri, AksharPillarInfo{AKSHAR_PILLAR_BASIC, "Native digits only (doi_rules.cpp)"});
    if (clean == "gom") return std::make_unique<FunctionRuleProvider>(&rules::transliterateKonkani, AksharPillarInfo{AKSHAR_PILLAR_BASIC, "Native digits only (gom_rules.cpp)"});
    if (clean == "gu") return std::make_unique<FunctionRuleProvider>(&rules::transliterateGujarati, AksharPillarInfo{AKSHAR_PILLAR_BASIC, "Native digits only (gu_rules.cpp)"});
    if (clean == "kn") return std::make_unique<FunctionRuleProvider>(&rules::transliterateKannada, AksharPillarInfo{AKSHAR_PILLAR_BASIC, "Native digits only (kn_rules.cpp)"});
    if (clean == "ks") return std::make_unique<FunctionRuleProvider>(&rules::transliterateKashmiri, AksharPillarInfo{AKSHAR_PILLAR_BASIC, "Native digits only (ks_rules.cpp)"});
    if (clean == "mai") return std::make_unique<FunctionRuleProvider>(&rules::transliterateMaithili, AksharPillarInfo{AKSHAR_PILLAR_BASIC, "Native digits only (mai_rules.cpp)"});
    if (clean == "ml") return std::make_unique<FunctionRuleProvider>(&rules::transliterateMalayalam, AksharPillarInfo{AKSHAR_PILLAR_BASIC, "Native digits only (ml_rules.cpp)"});
    if (clean == "mni") return std::make_unique<FunctionRuleProvider>(&rules::transliterateManipuri, AksharPillarInfo{AKSHAR_PILLAR_BASIC, "Native digits only (mni_rules.cpp)"});
    if (clean == "mr") return std::make_unique<FunctionRuleProvider>(&rules::transliterateMarathi, AksharPillarInfo{AKSHAR_PILLAR_BASIC, "Native digits only (mr_rules.cpp)"});
    if (clean == "ne") return std::make_unique<FunctionRuleProvider>(&rules::transliterateNepali, AksharPillarInfo{AKSHAR_PILLAR_BASIC, "Native digits only (ne_rules.cpp)"});
    if (clean == "or") return std::make_unique<FunctionRuleProvider>(&rules::transliterateOdia, AksharPillarInfo{AKSHAR_PILLAR_BASIC, "Native digits only (or_rules.cpp)"});
    if (clean == "pa") return std::make_unique<FunctionRuleProvider>(&rules::transliteratePunjabi, AksharPillarInfo{AKSHAR_PILLAR_BASIC, "Native digits only (pa_rules.cpp)"});
    if (clean == "sa") return std::make_unique<FunctionRuleProvider>(&rules::transliterateSanskrit, AksharPillarInfo{AKSHAR_PILLAR_BASIC, "Native digits only (sa_rules.cpp)"});
    if (clean == "sat") return std::make_unique<FunctionRuleProvider>(&rules::transliterateSantali, AksharPillarInfo{AKSHAR_PILLAR_BASIC, "Native digits only (sat_rules.cpp)"});
    if (clean == "sd") return std::make_unique<FunctionRuleProvider>(&rules::transliterateSindhi, AksharPillarInfo{AKSHAR_PILLAR_BASIC, "Native digits only (sd_rules.cpp)"});
    if (clean == "si") return std::make_unique<FunctionRuleProvider>(&rules::transliterateSinhala, AksharPillarInfo{AKSHAR_PILLAR_BASIC, "Native digits only (si_rules.cpp)"});
    if (clean == "ta") return std::make_unique<FunctionRuleProvider>(&rules::transliterateTamil, AksharPillarInfo{AKSHAR_PILLAR_BASIC, "Native digits only (ta_rules.cpp)"});
    if (clean == "te") return std::make_unique<FunctionRuleProvider>(&rules::transliterateTelugu, AksharPillarInfo{AKSHAR_PILLAR_BASIC, "Native digits only (te_rules.cpp)"});
    if (clean == "ur") return std::make_unique<FunctionRuleProvider>(&rules::transliterateUrdu, AksharPillarInfo{AKSHAR_PILLAR_BASIC, "Native digits only (ur_rules.cpp)"});
    // English ("en") does not need digit mapping or syllable rules.
    return nullptr;
}

} // namespace akshar
