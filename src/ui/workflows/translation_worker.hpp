#pragma once

#include <functional>
#include <memory>
#include <stop_token>
#include <vector>

#include <QObject>
#include <QThreadPool>

#include "pixelpin/contracts/i_translator_service.hpp"
#include "pixelpin/contracts/settings_data.hpp"

namespace pixelpin::ui {

class TranslationWorker final : public QObject {
public:
    using Completion = std::function<void(contracts::TranslationOutcome)>;

    TranslationWorker(contracts::ITranslatorService& translator, contracts::IOcrEngine* ocr);
    ~TranslationWorker() override;

    std::shared_ptr<std::stop_source> submit(
        QObject& recipient, contracts::ImageBuffer image, contracts::SettingsData settings,
        Completion completion, contracts::ITranslatorService::StreamCallback stream = {});

private:
    contracts::ITranslatorService& translator_;
    contracts::IOcrEngine* ocr_;
    QThreadPool pool_;
    std::vector<std::weak_ptr<std::stop_source>> pending_;
};

}  // namespace pixelpin::ui
