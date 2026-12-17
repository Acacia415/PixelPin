#include "ui/foundation/ocr_worker.hpp"

#include <algorithm>
#include <exception>
#include <utility>

#include <QPointer>

namespace swooframe::ui {

OcrWorker::OcrWorker(std::shared_ptr<contracts::IOcrEngine> engine) : engine_(std::move(engine)) {
    pool_.setMaxThreadCount(1);
    pool_.setExpiryTimeout(3000);
}

OcrWorker::~OcrWorker() {
    for (const auto& job : pending_) {
        if (const auto request = job.lock()) request->request_stop();
    }
    pool_.clear();
    pool_.waitForDone();
}

OcrRequest OcrWorker::submit(QObject& recipient, contracts::ImageBuffer image,
                            contracts::OcrOptions options, Completion completion) {
    if (!engine_ || image.empty() || !completion) return {};
    std::erase_if(pending_, [](const auto& job) { return job.expired(); });
    const auto request = std::make_shared<std::stop_source>();
    pending_.push_back(request);
    const QPointer<QObject> target(&recipient);
    pool_.start([this, request, target, engine = engine_, image = std::move(image),
                 options = std::move(options), completion = std::move(completion)]() mutable {
        if (request->stop_requested()) return;
        contracts::OcrResult result;
        try {
            result = engine->recognize(image, options, request->get_token());
        } catch (const std::exception& error) {
            result.ok = false;
            result.errorMessage = std::string(error.what()).substr(0, 600);
        } catch (...) {
            result.ok = false;
            result.errorMessage = "文字识别失败";
        }
        if (request->stop_requested()) return;
        QMetaObject::invokeMethod(this, [request, target, result = std::move(result),
                                       completion = std::move(completion)]() mutable {
            if (target && !request->stop_requested()) completion(std::move(result));
        }, Qt::QueuedConnection);
    });
    return request;
}

}  // namespace swooframe::ui
