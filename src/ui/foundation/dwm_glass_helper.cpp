#include "ui/foundation/dwm_glass_helper.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <random>

#include <QApplication>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>

#include "ui/foundation/theme_manager.hpp"
#include "ui/foundation/ui_theme_tokens.hpp"

#ifdef _WIN32
#include <dwmapi.h>
#include <windows.h>
#endif

namespace pixelpin::ui {
namespace {

#ifdef _WIN32
struct Win32AccentPolicy { int accentState; uint32_t accentFlags; uint32_t gradientColor; int animationId; };
struct Win32CompositionAttribData { int attrib; void* pvData; std::size_t cbData; };

bool applyWin32AccentBlur(HWND hwnd, bool enabled, bool isDark, int osBuild) noexcept {
    HMODULE user32 = ::GetModuleHandleW(L"user32.dll");
    if (!user32) return false;
    using SetCompFn = BOOL(WINAPI*)(HWND, Win32CompositionAttribData*);
    const auto setter = reinterpret_cast<SetCompFn>(
        reinterpret_cast<void*>(::GetProcAddress(user32, "SetWindowCompositionAttribute")));
    if (!setter) return false;
    if (!enabled) {
        Win32AccentPolicy policy{0, 0, 0, 0};
        Win32CompositionAttribData data{19, &policy, sizeof(policy)};
        return setter(hwnd, &data) != FALSE;
    }
    const uint32_t tint = isDark ? 0x3836281EU : 0x22FCFBF9U;
    if (osBuild < 22000) {
        Win32AccentPolicy policy{3, 2, 0, 0};
        Win32CompositionAttribData data{19, &policy, sizeof(policy)};
        return setter(hwnd, &data) != FALSE;
    }
    for (const int state : {4, 3}) {
        Win32AccentPolicy policy{state, 2, state == 4 ? tint : 0U, 0};
        Win32CompositionAttribData data{19, &policy, sizeof(policy)};
        if (setter(hwnd, &data) != FALSE) return true;
    }
    return false;
}
#endif

const QPixmap& legacyNoisePixmap() {
    static const QPixmap kNoise = []() {
        QImage img(128, 128, QImage::Format_Grayscale8);
        std::mt19937 rng(0x50697850U);
        std::uniform_int_distribution<int> dist(0, 255);
        for (int y = 0; y < 128; ++y) {
            uchar* row = img.scanLine(y);
            for (int x = 0; x < 128; ++x) {
                row[x] = static_cast<uchar>(dist(rng));
            }
        }
        return QPixmap::fromImage(img);
    }();
    return kNoise;
}

}  // namespace

bool isFrostedGlassEffect(const QString& effect) noexcept {
    return effect.trimmed().compare(QStringLiteral("solid"), Qt::CaseInsensitive) != 0;
}

bool isEffectiveAppDark(std::optional<bool> explicitDark) noexcept {
    if (explicitDark.has_value()) {
        return *explicitDark;
    }
    const auto* app = QApplication::instance();
    return app && app->property("effectiveDarkMode").toBool();
}

int queryWindowsBuildNumber() noexcept {
#ifdef _WIN32
    static const int kBuild = []() {
        HMODULE ntdll = ::GetModuleHandleW(L"ntdll.dll");
        if (!ntdll) return 22000;
        using RtlGetNtVersionNumbersFn = void(WINAPI*)(DWORD*, DWORD*, DWORD*);
        const auto fn = reinterpret_cast<RtlGetNtVersionNumbersFn>(
            reinterpret_cast<void*>(::GetProcAddress(ntdll, "RtlGetNtVersionNumbers")));
        if (!fn) return 22000;
        DWORD major = 0, minor = 0, build = 0;
        fn(&major, &minor, &build);
        return static_cast<int>(build & 0x0FFFFFFFU);
    }();
    return kBuild;
#else
    return 0;
#endif
}

QImage blurImagePatch(const QImage& srcPatch) {
    if (srcPatch.isNull() || srcPatch.width() < 2 || srcPatch.height() < 2) {
        return srcPatch;
    }
    const int origW = srcPatch.width();
    const int origH = srcPatch.height();
    const int smallW = std::max(2, static_cast<int>(std::lround(origW * 0.25)));
    const int smallH = std::max(2, static_cast<int>(std::lround(origH * 0.25)));
    const QImage small = srcPatch.convertToFormat(QImage::Format_RGBA8888)
                             .scaled(smallW, smallH, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    const QImage tiny = small.scaled(std::max(1, smallW / 3), std::max(1, smallH / 3), Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    return tiny.scaled(origW, origH, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
}

bool applyNativeBackdrop(QWidget* widget, const QString& effect, std::optional<bool> dark, bool themedCaption) {
    if (!widget || !QApplication::instance() || QGuiApplication::platformName() == QStringLiteral("offscreen")) {
        return false;
    }
#ifdef _WIN32
    const HWND hwnd = reinterpret_cast<HWND>(widget->winId());
    if (!hwnd) {
        return false;
    }
    const bool isDark = isEffectiveAppDark(dark);
    const bool frosted = isFrostedGlassEffect(effect) && !isSystemHighContrastEnabled();
    const int osBuild = queryWindowsBuildNumber();

    const int cornerRound = 2;
    ::DwmSetWindowAttribute(hwnd, 33, &cornerRound, sizeof(cornerRound));
    const BOOL darkAttr = isDark ? TRUE : FALSE;
    ::DwmSetWindowAttribute(hwnd, 20, &darkAttr, sizeof(darkAttr));

    const bool isFrameless = widget->windowFlags().testFlag(Qt::FramelessWindowHint);
    if (themedCaption && !isFrameless) {
        const UiSurfaceTokens capTokens = deriveSurfaceTokens({}, isDark, false);
        const QColor capBg = capTokens.windowSolid;
        const QColor capFg = capTokens.textPrimary;
        const COLORREF bgRef = RGB(capBg.red(), capBg.green(), capBg.blue());
        const COLORREF fgRef = RGB(capFg.red(), capFg.green(), capFg.blue());
        if (SUCCEEDED(::DwmSetWindowAttribute(hwnd, 35, &bgRef, sizeof(bgRef)))) {
            ::DwmSetWindowAttribute(hwnd, 36, &fgRef, sizeof(fgRef));
        }
    }

    if (!frosted) {
        applyWin32AccentBlur(hwnd, false, isDark, osBuild);
        const MARGINS zeroMargins{0, 0, 0, 0};
        ::DwmExtendFrameIntoClientArea(hwnd, &zeroMargins);
        const int noneBackdrop = 1;
        ::DwmSetWindowAttribute(hwnd, 38, &noneBackdrop, sizeof(noneBackdrop));
        return true;
    }
    if (!isFrameless) {
        applyWin32AccentBlur(hwnd, false, isDark, osBuild);
        const int acrylicBackdrop = 3;
        if (osBuild >= 22000 && SUCCEEDED(::DwmSetWindowAttribute(hwnd, 38, &acrylicBackdrop, sizeof(acrylicBackdrop)))) {
            const MARGINS fullSheet{-1, -1, -1, -1};
            ::DwmExtendFrameIntoClientArea(hwnd, &fullSheet);
            return true;
        }
        const MARGINS zeroMargins{0, 0, 0, 0};
        ::DwmExtendFrameIntoClientArea(hwnd, &zeroMargins);
    }
    return applyWin32AccentBlur(hwnd, true, isDark, osBuild);
#else
    (void)effect; (void)dark; (void)themedCaption;
    return false;
#endif
}

GlassDialog::GlassDialog(QWidget* parent, QString effect, QColor accentColor, std::optional<bool> dark)
    : QDialog(parent), effect_(std::move(effect)), accentColor_(accentColor), dark_(dark) {
    setObjectName(QStringLiteral("glassDialog"));
    if (QApplication::instance() && QGuiApplication::platformName() != QStringLiteral("offscreen")) {
        setAttribute(Qt::WA_TranslucentBackground, true);
    }
    setStyleSheet(buildGlassStylesheet(accentColor_, dark_, effect_));
}

void GlassDialog::setGlassEffect(const QString& effect) {
    setGlassAppearance(effect, accentColor_, dark_);
}

void GlassDialog::setGlassAppearance(const QString& effect, const QColor& accent, std::optional<bool> dark) {
    if (effect_ == effect && accentColor_ == accent && dark_ == dark) return;
    const bool backdropChanged = effect_ != effect || dark_ != dark;
    effect_ = effect;
    accentColor_ = accent;
    dark_ = dark;
    setStyleSheet(buildGlassStylesheet(accentColor_, dark_, effect_));
    if (isVisible() && backdropChanged) refreshNativeBackdrop();
    update();
}

qreal GlassDialog::glassCornerRadius() const noexcept {
    return windowFlags().testFlag(Qt::FramelessWindowHint) ? 12.0 : 0.0;
}

void GlassDialog::paintEvent(QPaintEvent* /*event*/) {
    QPainter painter(this);
    const bool legacyFrosted = QApplication::instance()
        && QGuiApplication::platformName() != QStringLiteral("offscreen")
        && queryWindowsBuildNumber() > 0 && queryWindowsBuildNumber() < 22000
        && isFrostedGlassEffect(effect_) && !isSystemHighContrastEnabled();
    const qreal radius = glassCornerRadius();
    QPainterPath clip;
    if (legacyFrosted) {
        painter.setRenderHint(QPainter::Antialiasing, true);
        clip.addRoundedRect(QRectF(rect()), radius, radius);
        painter.fillPath(clip, isEffectiveAppDark(dark_) ? QColor(30, 40, 54, 84) : QColor(245, 248, 252, 84));
    }
    paintGlassSurface(painter, QRectF(rect()), GlassSurfaceRole::Window, effect_, radius, dark_, accentColor_);
    if (legacyFrosted) {
        painter.setClipPath(clip);
        painter.setOpacity(0.03);
        painter.drawTiledPixmap(rect(), legacyNoisePixmap());
    }
}

void GlassDialog::showEvent(QShowEvent* event) {
    QDialog::showEvent(event);
    refreshNativeBackdrop();
}

void GlassDialog::refreshNativeBackdrop() {
    nativeBackdropEnabled_ = applyNativeBackdrop(this, effect_, dark_, themedCaption_);
}

GlassCard::GlassCard(QWidget* parent, QString effect, std::optional<bool> dark)
    : QFrame(parent), effect_(std::move(effect)), dark_(dark) {}

void GlassCard::setGlassEffect(const QString& effect) {
    setGlassAppearance(effect, dark_);
}

void GlassCard::setGlassAppearance(const QString& effect, std::optional<bool> dark) {
    if (effect_ == effect && dark_ == dark) return;
    effect_ = effect;
    dark_ = dark;
    update();
}

void GlassCard::paintEvent(QPaintEvent* /*event*/) {
    QPainter p(this);
    paintGlassSurface(p, QRectF(rect()), GlassSurfaceRole::Card, effect_, 12.0, dark_);
}

}  // namespace pixelpin::ui
