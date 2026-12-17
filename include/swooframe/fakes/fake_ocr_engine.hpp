#pragma once

#include <algorithm>
#include <stop_token>
#include <string>
#include <utility>
#include <vector>

#include "swooframe/contracts/i_ocr_engine.hpp"

namespace swooframe::fakes {

class FakeOcrEngine final : public contracts::IOcrEngine {
public:
    void setCannedText(std::string line1, std::string line2 = "Swooframe Native C++20") {
        cannedLine1_ = std::move(line1);
        cannedLine2_ = std::move(line2);
    }

    void setCannedQrPayload(std::string payload) { qrPayload_ = std::move(payload); }

    [[nodiscard]] contracts::OcrResult recognize(
        const contracts::ImageBuffer& image,
        const contracts::OcrOptions& options = {},
        std::stop_token stopToken = {}) override {
        if (stopToken.stop_requested()) {
            return {false, "Cancelled", {}, {}, {}, {}, 0};
        }
        if (image.empty()) {
            return {false, "Empty image buffer", {}, {}, {}, {}, 0};
        }
        auto sanitize = [&](std::string s) {
            if (options.removeSpaces) {
                s.erase(std::remove(s.begin(), s.end(), ' '), s.end());
            }
            return s;
        };
        const int32_t w = std::max<int32_t>(32, image.width() - 16);
        const int32_t hLine = std::max<int32_t>(12, std::min<int32_t>(24, image.height() / 3));

        contracts::OcrLine l1;
        l1.text = sanitize(cannedLine1_);
        l1.bounds = {8, 8, w, hLine};
        l1.polygon = {{{8, 8}, {8 + w, 8}, {8 + w, 8 + hLine}, {8, 8 + hLine}}};
        l1.words.push_back({l1.text, l1.bounds, l1.polygon, 0.99f});

        contracts::OcrLine l2;
        l2.text = sanitize(cannedLine2_);
        l2.bounds = {8, 12 + hLine, w, hLine};
        l2.polygon = {{{8, l2.bounds.y}, {8 + w, l2.bounds.y}, {8 + w, l2.bounds.bottom()}, {8, l2.bounds.bottom()}}};
        l2.words.push_back({l2.text, l2.bounds, l2.polygon, 0.98f});

        contracts::OcrResult res;
        res.ok = true;
        res.lines = {l1, l2};
        contracts::OcrParagraph para;
        para.text = options.mergeParagraphs ? (l1.text + " " + l2.text) : (l1.text + "\n" + l2.text);
        para.bounds = {8, 8, w, hLine * 2 + 4};
        para.lines = res.lines;
        res.paragraphs.push_back(std::move(para));
        res.fullText = l1.text + "\n" + l2.text;
        if (options.detectQrCodes && !qrPayload_.empty()) {
            res.qrCodes = scanQrCodes(image, stopToken);
        }
        res.elapsedMs = 4;
        return res;
    }

    [[nodiscard]] std::vector<contracts::QrCodeHit> scanQrCodes(
        const contracts::ImageBuffer& image, std::stop_token stopToken = {}) override {
        if (stopToken.stop_requested() || image.empty() || qrPayload_.empty()) {
            return {};
        }
        const int32_t sz = std::min<int32_t>({64, image.width(), image.height()});
        contracts::QrCodeHit hit;
        hit.payload = qrPayload_;
        hit.bounds = {0, 0, sz, sz};
        hit.corners = {{{0, 0}, {sz, 0}, {sz, sz}, {0, sz}}};
        return {hit};
    }

    [[nodiscard]] std::vector<contracts::OcrLanguageComponent> languageCatalog() const override {
        return {{"zh-Hans-CN", "简体中文", contracts::OcrLanguageSource::Bundled},
                {"en-US", "English", contracts::OcrLanguageSource::Bundled}};
    }

    void releaseIdleResources() override { ++releaseCount_; }
    [[nodiscard]] int releaseCount() const noexcept { return releaseCount_; }

private:
    std::string cannedLine1_ = "Hello Swooframe";
    std::string cannedLine2_ = "Native C++20 OCR";
    std::string qrPayload_ = "https://swooframe.local/qr-test";
    int releaseCount_ = 0;
};

}  // namespace swooframe::fakes
