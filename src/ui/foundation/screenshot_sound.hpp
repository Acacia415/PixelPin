#pragma once

#include <QByteArray>

namespace swooframe::ui {

enum class ScreenshotSoundTiming { Started = 1, Pinned = 2, Saved = 4, QuickSaved = 8, Copied = 16 };

[[nodiscard]] const QByteArray& shutterSoundWav();
void playScreenshotSound(int mask, ScreenshotSoundTiming event);

}  // namespace swooframe::ui
