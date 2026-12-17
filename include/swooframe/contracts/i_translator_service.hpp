#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <stop_token>
#include <string>
#include <vector>

#include "swooframe/contracts/geometry.hpp"
#include "swooframe/contracts/i_ocr_engine.hpp"
#include "swooframe/contracts/image_buffer.hpp"

namespace swooframe::contracts {

enum class ProxyMode : uint8_t {
    System = 0,
    Direct = 1,
    Http = 2,
    Socks5 = 3
};

struct ProxyConfig {
    ProxyMode mode = ProxyMode::System;
    std::string address;
};

enum class TranslateProviderKind : uint8_t {
    LocalOllama = 0,
    OpenAiCompatible = 1,
    YoudaoImage = 2,
    BaiduImage = 3
};

struct TranslateRequest {
    ImageBuffer image;
    std::vector<OcrParagraph> precomputedOcr;
    TranslateProviderKind provider = TranslateProviderKind::LocalOllama;
    std::string sourceLang = "auto";
    std::string targetLang = "zh-CHS";
    std::string fallbackLang = "en";
    bool enableFallback = true;
    bool useVisionDirect = false;
    std::string apiBaseUrl;
    std::string apiKey;
    std::string appIdOrKey;
    std::string appSecret;
    std::string modelName;
    ProxyConfig proxy;
};

struct TranslatedBlock {
    std::size_t blockIndex = 0;
    PixelRect bounds;
    std::string sourceText;
    std::string translatedText;
    bool isComplete = false;
};

struct TranslationOutcome {
    bool ok = true;
    bool fromCache = false;
    std::string errorMessage;
    std::vector<TranslatedBlock> blocks;
    std::string fullTranslatedText;
    // Optional provider-rendered RGBA image mapped back to the source pixels.
    std::shared_ptr<const ImageBuffer> renderedImage{};
};

struct ConnectivityReport {
    bool ok = false;
    int httpStatus = 0;
    int64_t latencyMs = 0;
    std::string message;
};

class ITranslatorService {
public:
    using StreamCallback = std::function<void(const TranslatedBlock&)>;

    virtual ~ITranslatorService() = default;

    [[nodiscard]] virtual TranslationOutcome translate(
        const TranslateRequest& request,
        StreamCallback onStreamUpdate = {},
        std::stop_token stopToken = {}) = 0;

    [[nodiscard]] virtual ConnectivityReport verifyConnectivity(
        const TranslateRequest& probeConfig, std::stop_token stopToken = {}) = 0;

    virtual void clearCache() = 0;
};

}  // namespace swooframe::contracts
