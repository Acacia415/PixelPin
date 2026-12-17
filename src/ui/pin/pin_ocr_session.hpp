#pragma once

#include <memory>
#include <stop_token>

#include <QtGlobal>

namespace swooframe::contracts { class IOcrEngine; }

namespace swooframe::ui {

class OcrWorker;

struct PinOcrSession {
    contracts::IOcrEngine* engine = nullptr;
    OcrWorker* worker = nullptr;
    std::shared_ptr<std::stop_source> request;
    qint64 imageKey = 0;
    bool completed = false, selectable = true, copyWhenReady = false;

    void cancel() {
        if (request) request->request_stop();
        request.reset();
    }
};

}  // namespace swooframe::ui
