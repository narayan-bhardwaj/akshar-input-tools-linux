/**
 * Registers all 24 Akshar input methods with Fcitx 5 and forwards key/reset events
 * to each InputContext's AksharState property.
 */
#include "akshar_engine.h"
#include <fcitx/addonmanager.h>

namespace akshar {

AksharEngine::AksharEngine(fcitx::Instance *instance)
    : instance_(instance),
      factory_([this](fcitx::InputContext &ic) {
          return new AksharState(this, &ic);
      }),
      coreHandle_(akshar_engine_create(nullptr)),
      aliveFlag_(std::make_shared<std::atomic<bool>>(true)) {
    instance_->inputContextManager().registerProperty("aksharState", &factory_);
}

AksharEngine::~AksharEngine() {
    aliveFlag_->store(false, std::memory_order_release);
    if (coreHandle_) {
        akshar_engine_destroy(coreHandle_);
        coreHandle_ = nullptr;
    }
}

void AksharEngine::keyEvent(const fcitx::InputMethodEntry &entry, fcitx::KeyEvent &keyEvent) {
    auto *state = keyEvent.inputContext()->propertyFor(&factory_);
    if (state) {
        state->keyEvent(entry, keyEvent);
    }
}

void AksharEngine::reset(const fcitx::InputMethodEntry &entry, fcitx::InputContextEvent &event) {
    FCITX_UNUSED(entry);
    auto *state = event.inputContext()->propertyFor(&factory_);
    if (state) {
        state->reset();
    }
}

void AksharEngine::deactivate(const fcitx::InputMethodEntry &entry, fcitx::InputContextEvent &event) {
    FCITX_UNUSED(entry);
    auto *state = event.inputContext()->propertyFor(&factory_);
    if (state) {
        state->reset();
    }
}

std::vector<fcitx::InputMethodEntry> AksharEngine::listInputMethods() {
    std::vector<fcitx::InputMethodEntry> entries;

    size_t count = 0;
    const AksharLanguage *langs = akshar_get_supported_languages(&count);

    for (size_t i = 0; i < count; ++i) {
        std::string uniqueId = std::string("akshar-") + langs[i].code;
        std::string displayName = std::string("Akshar (") + langs[i].name + ")";
        fcitx::InputMethodEntry entry(uniqueId, displayName, langs[i].code, "akshar");
        entry.setNativeName(langs[i].name);
        entry.setLabel(langs[i].code);
        entry.setIcon("akshar-input-tools");
        entries.push_back(std::move(entry));
    }

    return entries;
}

std::string AksharEngine::getGoogleLangCode(const std::string &uniqueName, const std::string &langCode) {
    if (!langCode.empty()) {
        return langCode;
    }
    if (uniqueName.rfind("akshar-", 0) == 0 && uniqueName.length() >= 9) {
        return uniqueName.substr(7);
    }
    return "hi";
}

fcitx::AddonInstance *AksharEngineFactory::create(fcitx::AddonManager *manager) {
    return new AksharEngine(manager->instance());
}

} // namespace akshar

FCITX_ADDON_FACTORY(akshar::AksharEngineFactory)
