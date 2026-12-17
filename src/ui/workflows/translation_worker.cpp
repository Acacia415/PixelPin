#include "ui/workflows/translation_worker.hpp"

#include <algorithm>
#include <exception>
#include <utility>

#include <QPointer>

#include "ui/overlay/overlay_translate_layer.hpp"

namespace swooframe::ui {

TranslationWorker::TranslationWorker(contracts::ITranslatorService& translator, contracts::IOcrEngine* ocr)
    : translator_(translator), ocr_(ocr) {
    pool_.setMaxThreadCount(1);
    pool_.setExpiryTimeout(3000);
}

TranslationWorker::~TranslationWorker() {
    for (const auto& job : pending_) {
        if (const auto request = job.lock()) request->request_stop();
    }
    pool_.clear();
    pool_.waitForDone();
}

std::shared_ptr<std::stop_source> TranslationWorker::beginRequest() {
    std::erase_if(pending_, [](const auto& job) { return job.expired(); });
    const auto request = std::make_shared<std::stop_source>();
    pending_.push_back(request);
    return request;
}

std::shared_ptr<std::stop_source> TranslationWorker::submit(
    QObject& recipient, contracts::ImageBuffer image, contracts::SettingsData settings,
    Completion completion, contracts::ITranslatorService::StreamCallback stream) {
    if (image.empty() || !completion) return {};
    const auto request = beginRequest();
    const QPointer<QObject> target(&recipient);
    pool_.start([this, request, target, image = std::move(image), settings = std::move(settings),
                 completion = std::move(completion), stream = std::move(stream)]() mutable {
        if (request->stop_requested()) return;
        const auto onBlock = [this, request, target, stream](const contracts::TranslatedBlock& block) {
            if (!stream || request->stop_requested()) return;
            QMetaObject::invokeMethod(this, [request, target, stream, block] {
                if (target && !request->stop_requested()) stream(block);
            }, Qt::QueuedConnection);
        };
        contracts::TranslationOutcome outcome;
        try {
            outcome = translateScreenshot(translator_, ocr_, image, settings, onBlock, request->get_token());
        } catch (const std::exception& error) {
            outcome.ok = false;
            outcome.errorMessage = std::string(error.what()).substr(0, 600);
        } catch (...) {
            outcome.ok = false;
            outcome.errorMessage = "翻译失败";
        }
        if (request->stop_requested()) return;
        QMetaObject::invokeMethod(this,
            [request, target, outcome = std::move(outcome), completion = std::move(completion)]() mutable {
                if (target && !request->stop_requested()) completion(std::move(outcome));
            }, Qt::QueuedConnection);
    });
    return request;
}

std::shared_ptr<std::stop_source> TranslationWorker::submitProbe(
    QObject& recipient, contracts::TranslateRequest config, ProbeCompletion completion) {
    if (!completion) return {};
    const auto request = beginRequest();
    const QPointer<QObject> target(&recipient);
    pool_.start([this, request, target, config = std::move(config), completion = std::move(completion)]() mutable {
        if (request->stop_requested()) return;
        contracts::ConnectivityReport report;
        try {
            report = translator_.verifyConnectivity(config, request->get_token());
        } catch (const std::exception& error) {
            report.message = std::string(error.what()).substr(0, 600);
        } catch (...) {
            report.message = "翻译连通性测试失败";
        }
        if (request->stop_requested()) return;
        QMetaObject::invokeMethod(this, [request, target, report = std::move(report),
                                       completion = std::move(completion)]() mutable {
            if (target && !request->stop_requested()) completion(std::move(report));
        }, Qt::QueuedConnection);
    });
    return request;
}

}  // namespace swooframe::ui
