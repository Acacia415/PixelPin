#pragma once

#include <functional>
#include <memory>
#include <vector>

#include <QObject>
#include <QThreadPool>

#include "pixelpin/contracts/i_ocr_engine.hpp"

namespace pixelpin::ui {

using OcrRequest = std::shared_ptr<std::stop_source>;

class OcrWorker final : public QObject {
public:
    using Completion = std::function<void(contracts::OcrResult)>;

    explicit OcrWorker(std::shared_ptr<contracts::IOcrEngine> engine);
    ~OcrWorker() override;

    [[nodiscard]] OcrRequest submit(QObject& recipient, contracts::ImageBuffer image,
                                    contracts::OcrOptions options, Completion completion);

private:
    std::shared_ptr<contracts::IOcrEngine> engine_;
    QThreadPool pool_;
    std::vector<std::weak_ptr<std::stop_source>> pending_;
};

}  // namespace pixelpin::ui
