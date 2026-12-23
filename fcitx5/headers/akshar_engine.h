/**
 * Fcitx 5 InputMethodEngineV2 plugin owning the shared libakshar.so engine handle
 * and an atomic lifetime flag guarding asynchronous Google API callbacks.
 */
#ifndef _AKSHAR_ENGINE_H_
#define _AKSHAR_ENGINE_H_

#include <atomic>
#include <memory>
#include <fcitx/inputmethodengine.h>
#include <fcitx/addonfactory.h>
#include <fcitx/instance.h>
#include <fcitx/inputcontextmanager.h>
#include "akshar_state.h"
#include "../../core/include/akshar.h"

namespace akshar {

class AksharEngine : public fcitx::InputMethodEngineV2 {
public:
    AksharEngine(fcitx::Instance *instance);
    ~AksharEngine() override;

    void keyEvent(const fcitx::InputMethodEntry &entry, fcitx::KeyEvent &keyEvent) override;
    void reset(const fcitx::InputMethodEntry &entry, fcitx::InputContextEvent &event) override;
    void deactivate(const fcitx::InputMethodEntry &entry, fcitx::InputContextEvent &event) override;
    std::vector<fcitx::InputMethodEntry> listInputMethods() override;

    fcitx::Instance *instance() const { return instance_; }
    ::AksharEngine *rawCore() const { return coreHandle_; }
    fcitx::FactoryFor<AksharState> &factory() { return factory_; }
    std::shared_ptr<std::atomic<bool>> aliveFlag() const { return aliveFlag_; }

    static std::string getGoogleLangCode(const std::string &uniqueName, const std::string &langCode);

private:
    fcitx::Instance *instance_;
    fcitx::FactoryFor<AksharState> factory_;
    ::AksharEngine *coreHandle_;
    std::shared_ptr<std::atomic<bool>> aliveFlag_;
};

class AksharEngineFactory : public fcitx::AddonFactory {
public:
    fcitx::AddonInstance *create(fcitx::AddonManager *manager) override;
};

} // namespace akshar

#endif // _AKSHAR_ENGINE_H_
