#pragma once

#include <array>
#include <cstdint>
#include <stop_token>
#include <string>
#include <vector>

#include "swooframe/contracts/geometry.hpp"
#include "swooframe/contracts/image_buffer.hpp"

namespace swooframe::contracts {

struct OcrWord {
    std::string text;
    PixelRect bounds;
    std::array<PixelPoint, 4> polygon{};
    float confidence = 1.0f;
};

struct OcrLine {
    std::string text;
    PixelRect bounds;
    std::array<PixelPoint, 4> polygon{};
    float confidence = 1.0f;
    std::vector<OcrWord> words;
};

struct OcrParagraph {
    std::string text;
    PixelRect bounds;
    std::vector<OcrLine> lines;
};

struct QrCodeHit {
    std::string payload;
    std::string symbology = "QR";
    PixelRect bounds;
    std::array<PixelPoint, 4> corners{};
};

struct OcrOptions {
    std::string language = "follow_software";
    bool mergeParagraphs = true;
    bool detectQrCodes = true;
    bool removeSpaces = false;
    int punctuationMode = 0;  // -1 preserves punctuation for later formatting against source geometry.
    std::string applicationLanguage{};
};

struct OcrResult {
    bool ok = true;
    std::string errorMessage;
    std::vector<OcrLine> lines;
    std::vector<OcrParagraph> paragraphs;
    std::vector<QrCodeHit> qrCodes;
    std::string fullText;
    int64_t elapsedMs = 0;
};

enum class OcrLanguageSource { Unavailable, Bundled, LocalModel, WindowsComponent };
struct OcrLanguageComponent {
    std::string tag, displayName;
    OcrLanguageSource source = OcrLanguageSource::Unavailable;
};

class IOcrEngine {
public:
    virtual ~IOcrEngine() = default;

    [[nodiscard]] virtual OcrResult recognize(
        const ImageBuffer& image,
        const OcrOptions& options = {},
        std::stop_token stopToken = {}) = 0;

    [[nodiscard]] virtual std::vector<QrCodeHit> scanQrCodes(
        const ImageBuffer& image, std::stop_token stopToken = {}) = 0;

    [[nodiscard]] virtual std::vector<OcrLanguageComponent> languageCatalog() const = 0;
    virtual void releaseIdleResources() = 0;
};

}  // namespace swooframe::contracts
