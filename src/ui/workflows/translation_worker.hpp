#pragma once

#include <functional>
#include <memory>
#include <stop_token>
#include <vector>

#include <QObject>
#include <QThreadPool>

#include "swooframe/contracts/i_translator_service.hpp"
#include "swooframe/contracts/settings_data.hpp"

namespace swooframe::ui {

class TranslationWorker final : public QObject {
public:
    using Completion = std::function<void(contracts::TranslationOutcome)>;
    using ProbeCompletion = std::function<void(contracts::ConnectivityReport)>;

    TranslationWorker(contracts::ITranslatorService& translator, contracts::IOcrEngine* ocr);
    ~TranslationWorker() override;

    std::shared_ptr<std::stop_source> submit(
        QObject& recipient, contracts::ImageBuffer image, contracts::SettingsData settings,
        Completion completion, contracts::ITranslatorService::StreamCallback stream = {});
    std::shared_ptr<std::stop_source> submitProbe(
        QObject& recipient, contracts::TranslateRequest request, ProbeCompletion completion);

private:
    std::shared_ptr<std::stop_source> beginRequest();
    contracts::ITranslatorService& translator_;
    contracts::IOcrEngine* ocr_;
    QThreadPool pool_;
    std::vector<std::weak_ptr<std::stop_source>> pending_;
};

}  // namespace swooframe::ui
