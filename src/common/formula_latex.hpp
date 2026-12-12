#pragma once

#include <QString>

#include "pixelpin/contracts/i_ai_toolbox_and_system.hpp"

namespace pixelpin::formula {

[[nodiscard]] contracts::FormulaRecognitionResult formatLatex(QString latex);

}  // namespace pixelpin::formula
