#include "ui/foundation/screenshot_sound.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

#include <QDataStream>
#include <QGuiApplication>
#include <QIODevice>
#include <QTimer>

#ifdef _WIN32
#include <windows.h>
#include <mmsystem.h>
#endif

namespace swooframe::ui {

const QByteArray& shutterSoundWav() {
    static const auto wav = [] {
        constexpr int sampleRate = 44100;
        constexpr int samples = int(sampleRate * 0.075);
        constexpr double twoPi = 2.0 * std::numbers::pi_v<double>;
        QByteArray payload;
        payload.reserve(44 + samples * 2);
        QDataStream stream(&payload, QIODevice::WriteOnly);
        stream.setByteOrder(QDataStream::LittleEndian);
        stream.writeRawData("RIFF", 4);
        stream << quint32(36 + samples * 2);
        stream.writeRawData("WAVEfmt ", 8);
        stream << quint32(16) << quint16(1) << quint16(1) << quint32(sampleRate)
               << quint32(sampleRate * 2) << quint16(2) << quint16(16);
        stream.writeRawData("data", 4);
        stream << quint32(samples * 2);
        uint32_t state = 0x5A17C3E9;
        for (int index = 0; index < samples; ++index) {
            const double t = double(index) / sampleRate;
            state = 1664525u * state + 1013904223u;
            const double noise = double(state >> 16) / 32768.0 - 1.0;
            double sample = 0.0;
            if (t < 0.022) {
                const double tone = 0.55 * std::sin(twoPi * 2450.0 * t) + 0.30 * std::sin(twoPi * 4200.0 * t);
                sample += std::exp(-t / 0.0032) * (tone + 0.35 * noise);
            }
            if (t >= 0.028) {
                const double dt = t - 0.028;
                const double tone = 0.60 * std::sin(twoPi * 1850.0 * dt) + 0.25 * std::sin(twoPi * 3320.0 * dt);
                sample += 0.85 * std::exp(-dt / 0.0052) * (tone + 0.25 * noise);
            }
            stream << qint16(std::nearbyint(std::clamp(sample * 0.30, -1.0, 1.0) * 32767.0));
        }
        return payload;
    }();
    return wav;
}

void playScreenshotSound(int mask, ScreenshotSoundTiming event) {
#ifdef _WIN32
    if (!(mask & int(event)) || QGuiApplication::platformName() != QStringLiteral("windows") ||
        qEnvironmentVariableIsSet("SWOOFRAME_DISABLE_HOST_SYSTEM_INTEGRATION")) return;
    QTimer::singleShot(0, qApp, [] {
        PlaySoundA(shutterSoundWav().constData(), nullptr, SND_MEMORY | SND_ASYNC | SND_NODEFAULT);
    });
#else
    Q_UNUSED(mask);
    Q_UNUSED(event);
#endif
}

}  // namespace swooframe::ui
