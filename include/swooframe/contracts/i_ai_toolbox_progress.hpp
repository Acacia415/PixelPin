#pragma once

#include <functional>
#include <variant>

#include "swooframe/contracts/i_ai_toolbox_and_system.hpp"

namespace swooframe::contracts {

enum class AiRecognitionTask : uint8_t { Table = 0, Document = 1, Formula = 2 };

struct AiRecognitionPreview {
    std::string text;
    int64_t characters = 0;
    int32_t lines = 0;
};

using AiRecognitionResult = std::variant<TableRecognitionResult, DocumentRecognitionResult, FormulaRecognitionResult>;

struct AiRecognitionOutcome {
    AiRecognitionResult result;
    std::string engineLabel;
    int64_t elapsedMs = 0;
};

class IAiToolboxProgress {
public:
    using PreviewCallback = std::function<void(AiRecognitionPreview)>;

    virtual ~IAiToolboxProgress() = default;
    [[nodiscard]] virtual AiRecognitionOutcome recognizeWithProgress(
        AiRecognitionTask task, const ImageBuffer& image, const PreviewCallback& onPreview, std::stop_token stop) = 0;
};

}  // namespace swooframe::contracts
