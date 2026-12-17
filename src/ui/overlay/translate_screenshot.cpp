#include "ui/overlay/overlay_translate_layer.hpp"

#include <utility>

#include "ui/foundation/ocr_application_language.hpp"

namespace swooframe::ui {

contracts::TranslateRequest makeTranslateRequest(const contracts::SettingsData& settings) {
    contracts::TranslateRequest req;
    req.provider = parseTranslateProviderKind(settings.translate_provider);
    req.sourceLang = settings.translate_source_lang;
    req.targetLang = settings.translate_target_lang;
    req.fallbackLang = settings.translate_fallback_lang;
    req.enableFallback = settings.translate_enable_fallback;
    req.useVisionDirect = settings.ai_use_vision;
    req.apiBaseUrl = settings.ai_api_base_url;
    req.apiKey = settings.ai_api_key;
    req.modelName = (req.provider == contracts::TranslateProviderKind::LocalOllama)
        ? settings.local_model
        : settings.ai_model;
    if (req.provider == contracts::TranslateProviderKind::YoudaoImage) {
        req.appIdOrKey = settings.youdao_app_key;
        req.appSecret = settings.youdao_app_secret;
    } else if (req.provider == contracts::TranslateProviderKind::BaiduImage) {
        req.appIdOrKey = settings.baidu_app_id;
        req.appSecret = settings.baidu_app_secret;
    }
    req.proxy = parseNetworkProxyConfig(settings.network_proxy);
    return req;
}

contracts::TranslationOutcome translateScreenshot(
    contracts::ITranslatorService& translator, contracts::IOcrEngine* ocr,
    const contracts::ImageBuffer& image, const contracts::SettingsData& settings,
    contracts::ITranslatorService::StreamCallback stream, std::stop_token stop) {
    auto req = makeTranslateRequest(settings);
    req.image = image;

    if (!req.useVisionDirect && ocr
        && (req.provider == contracts::TranslateProviderKind::LocalOllama
            || req.provider == contracts::TranslateProviderKind::OpenAiCompatible)) {
        contracts::OcrOptions ocrOpts;
        ocrOpts.language = settings.ocr_language;
        ocrOpts.applicationLanguage = ocrApplicationLanguage(settings.app_language);
        ocrOpts.mergeParagraphs = true;
        ocrOpts.detectQrCodes = false;
        const auto ocrRes = ocr->recognize(image, ocrOpts, stop);
        if (ocrRes.ok) req.precomputedOcr = ocrRes.paragraphs;
    }
    if (stop.stop_requested()) return {};
    return translator.translate(req, std::move(stream), stop);
}

}  // namespace swooframe::ui
