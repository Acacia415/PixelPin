#pragma once

#include <QString>

#include "swooframe/contracts/i_ai_toolbox_and_system.hpp"

namespace swooframe::formula {

[[nodiscard]] contracts::FormulaRecognitionResult formatLatex(QString latex);

}  // namespace swooframe::formula
