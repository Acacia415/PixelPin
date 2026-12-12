#pragma once

#include <QString>

#include "pixelpin/contracts/i_ai_toolbox_progress.hpp"
#include "pixelpin/contracts/settings_data.hpp"

namespace pixelpin::core::toolbox {

QString recognizeVision(const contracts::ImageBuffer& image, const contracts::SettingsData& settings,
                        contracts::AiRecognitionTask task, const contracts::IAiToolboxProgress::PreviewCallback& onPreview,
                        std::stop_token stop);

}  // namespace pixelpin::core::toolbox
