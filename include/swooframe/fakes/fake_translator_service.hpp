#pragma once

#include <cstdint>
#include <stop_token>
#include <string>
#include <unordered_map>
#include <utility>

#include "swooframe/contracts/i_translator_service.hpp"

namespace swooframe::fakes {

class FakeTranslatorService final : public contracts::ITranslatorService {
public:
    [[nodiscard]] contracts::TranslationOutcome translate(
        const contracts::TranslateRequest& request,
        StreamCallback onStreamUpdate = {},
        std::stop_token stopToken = {}) override {
        if (stopToken.stop_requested()) {
            return {false, false, "Cancelled", {}, {}};
        }
        if (request.image.empty() && request.precomputedOcr.empty()) {
            return {false, false, "No image or OCR text provided", {}, {}};
        }
        const std::string key = makeCacheKey(request);
        if (const auto it = cache_.find(key); it != cache_.end()) {
            auto cached = it->second;
            cached.fromCache = true;
            if (onStreamUpdate) {
                for (const auto& b : cached.blocks) {
                    onStreamUpdate(b);
                }
            }
            return cached;
        }

        contracts::TranslationOutcome out;
        out.ok = true;
        if (!request.precomputedOcr.empty()) {
            for (std::size_t i = 0; i < request.precomputedOcr.size(); ++i) {
                const auto& p = request.precomputedOcr[i];
                contracts::TranslatedBlock blk{
                    i, p.bounds, p.text, "[" + request.targetLang + "] " + p.text, false};
                if (onStreamUpdate) {
                    onStreamUpdate(blk);
                }
                blk.isComplete = true;
                if (onStreamUpdate) {
                    onStreamUpdate(blk);
                }
                if (!out.fullTranslatedText.empty()) {
                    out.fullTranslatedText += "\n";
                }
                out.fullTranslatedText += blk.translatedText;
                out.blocks.push_back(std::move(blk));
            }
        } else {
            contracts::TranslatedBlock blk{
                0,
                {4, 4, request.image.width() > 8 ? request.image.width() - 8 : request.image.width(), 24},
                "Sample Source",
                "[" + request.targetLang + "] Sample Translated Overlay",
                true};
            if (onStreamUpdate) {
                onStreamUpdate(blk);
            }
            out.fullTranslatedText = blk.translatedText;
            out.blocks.push_back(std::move(blk));
        }
        cache_[key] = out;
        return out;
    }

    [[nodiscard]] contracts::ConnectivityReport verifyConnectivity(
        const contracts::TranslateRequest& probeConfig, std::stop_token stopToken = {}) override {
        if (stopToken.stop_requested()) {
            return {false, 0, 0, "Cancelled"};
        }
        return {simulateConnectivityOk_, simulateConnectivityOk_ ? 200 : 503, 5,
                simulateConnectivityOk_ ? ("Connected to fake provider (" + probeConfig.targetLang + ")")
                                        : "Simulated connectivity error"};
    }

    void clearCache() override { cache_.clear(); }
    void setSimulateConnectivityOk(bool ok) noexcept { simulateConnectivityOk_ = ok; }

private:
    [[nodiscard]] static std::string makeCacheKey(const contracts::TranslateRequest& r) {
        uint32_t sample = 0;
        if (!r.image.empty()) {
            const auto sp = r.image.bytes();
            for (std::size_t i = 0; i < sp.size() && i < 32; ++i) {
                sample = sample * 131u + sp[i];
            }
        }
        return std::to_string(static_cast<int>(r.provider)) + ":" + r.targetLang + ":" +
               std::to_string(r.image.width()) + "x" + std::to_string(r.image.height()) + ":" +
               std::to_string(sample) + ":" + std::to_string(r.precomputedOcr.size());
    }

    std::unordered_map<std::string, contracts::TranslationOutcome> cache_;
    bool simulateConnectivityOk_ = true;
};

}  // namespace swooframe::fakes
