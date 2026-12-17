#pragma once

#include <QString>

#include "swooframe/contracts/i_ai_toolbox_progress.hpp"
#include "swooframe/contracts/settings_data.hpp"

namespace swooframe::core::toolbox {

QString recognizeVision(const contracts::ImageBuffer& image, const contracts::SettingsData& settings,
                        contracts::AiRecognitionTask task, const contracts::IAiToolboxProgress::PreviewCallback& onPreview,
                        std::stop_token stop);

}  // namespace swooframe::core::toolbox
