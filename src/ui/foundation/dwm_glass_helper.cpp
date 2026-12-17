#include "ui/foundation/dwm_glass_helper.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <random>

#include <QApplication>
#include <QEvent>
#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QRadialGradient>

#include "ui/foundation/glass_caption_bar.hpp"
#include "ui/foundation/theme_manager.hpp"
#include "ui/foundation/ui_theme_tokens.hpp"

#ifdef _WIN32
#include <dwmapi.h>
#include <windows.h>
#endif

namespace swooframe::ui {
namespace {

#ifdef _WIN32
constexpr DWORD kDwmColorNone = 0xFFFFFFFEu;
constexpr DWORD kDwmColorDefault = 0xFFFFFFFFu;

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
    if (osBuild < 22000) {
        Win32AccentPolicy policy{3, 2, 0, 0};
        Win32CompositionAttribData data{19, &policy, sizeof(policy)};
        return setter(hwnd, &data) != FALSE;
    }
    // ABGR tint for Windows 11 ACCENT_ENABLE_ACRYLICBLURBEHIND (state 4)
    const uint32_t tint = isDark ? 0x4436281Eu : 0x3CFDFBF8u;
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
    const bool isFrameless = widget->windowFlags().testFlag(Qt::FramelessWindowHint);

    const int cornerPref = widget->isMaximized() ? 1 : 2;
    ::DwmSetWindowAttribute(hwnd, 33, &cornerPref, sizeof(cornerPref));
    const BOOL darkAttr = isDark ? TRUE : FALSE;
    ::DwmSetWindowAttribute(hwnd, 20, &darkAttr, sizeof(darkAttr));

    if (isFrameless) {
        const MARGINS zeroMargins{0, 0, 0, 0};
        ::DwmExtendFrameIntoClientArea(hwnd, &zeroMargins);
        if (!frosted) {
            applyWin32AccentBlur(hwnd, false, isDark, osBuild);
            return true;
        }
        return applyWin32AccentBlur(hwnd, true, isDark, osBuild);
    }

    // Standard non-frameless windows:
    // On Windows 10 (<22000), never activate ACCENT_ENABLE_BLURBEHIND on a GDI titlebar
    // window because DefWindowProc paints an opaque white box behind the title text.
    if (osBuild < 22000) {
        applyWin32AccentBlur(hwnd, false, isDark, osBuild);
        const MARGINS zeroMargins{0, 0, 0, 0};
        ::DwmExtendFrameIntoClientArea(hwnd, &zeroMargins);
        return false;
    }

    const UiSurfaceTokens capTokens = deriveSurfaceTokens({}, isDark, false);
    if (!frosted) {
        applyWin32AccentBlur(hwnd, false, isDark, osBuild);
        const MARGINS zeroMargins{0, 0, 0, 0};
        ::DwmExtendFrameIntoClientArea(hwnd, &zeroMargins);
        const int noneBackdrop = 1;
        ::DwmSetWindowAttribute(hwnd, 38, &noneBackdrop, sizeof(noneBackdrop));
        if (themedCaption) {
            const COLORREF bgRef = RGB(capTokens.windowSolid.red(), capTokens.windowSolid.green(), capTokens.windowSolid.blue());
            const COLORREF fgRef = RGB(capTokens.textPrimary.red(), capTokens.textPrimary.green(), capTokens.textPrimary.blue());
            if (SUCCEEDED(::DwmSetWindowAttribute(hwnd, 35, &bgRef, sizeof(bgRef)))) {
                ::DwmSetWindowAttribute(hwnd, 36, &fgRef, sizeof(fgRef));
            }
        } else {
            ::DwmSetWindowAttribute(hwnd, 35, &kDwmColorDefault, sizeof(kDwmColorDefault));
            ::DwmSetWindowAttribute(hwnd, 36, &kDwmColorDefault, sizeof(kDwmColorDefault));
        }
        return true;
    }

    applyWin32AccentBlur(hwnd, false, isDark, osBuild);
    const int acrylicBackdrop = 3;
    if (SUCCEEDED(::DwmSetWindowAttribute(hwnd, 38, &acrylicBackdrop, sizeof(acrylicBackdrop)))) {
        // Clear opaque caption color so Win11 Acrylic flows through the native titlebar.
        ::DwmSetWindowAttribute(hwnd, 35, &kDwmColorNone, sizeof(kDwmColorNone));
        const COLORREF fgRef = RGB(capTokens.textPrimary.red(), capTokens.textPrimary.green(), capTokens.textPrimary.blue());
        ::DwmSetWindowAttribute(hwnd, 36, &fgRef, sizeof(fgRef));
        const MARGINS fullSheet{-1, -1, -1, -1};
        ::DwmExtendFrameIntoClientArea(hwnd, &fullSheet);
        return true;
    }
    const MARGINS zeroMargins{0, 0, 0, 0};
    ::DwmExtendFrameIntoClientArea(hwnd, &zeroMargins);
    return applyWin32AccentBlur(hwnd, true, isDark, osBuild);
#else
    (void)effect; (void)dark; (void)themedCaption;
    return false;
#endif
}

GlassDialog::GlassDialog(
    QWidget* parent, QString effect, QColor accentColor, std::optional<bool> dark, bool manageRootStylesheet)
    : QDialog(parent), effect_(std::move(effect)), accentColor_(accentColor), dark_(dark),
      manageRootStylesheet_(manageRootStylesheet) {
    setObjectName(QStringLiteral("glassDialog"));
    setProperty("swooframeGlassDialog", true);
    if (!QApplication::instance() || QApplication::font().pixelSize() != 14) {
        QFont f = font();
        f.setPixelSize(14);
        setFont(f);
    }
    if (QApplication::instance() && QGuiApplication::platformName() != QStringLiteral("offscreen")) {
        setAttribute(Qt::WA_TranslucentBackground, true);
    }
    if (manageRootStylesheet_) {
        setStyleSheet(buildGlassStylesheet(accentColor_, dark_, effect_));
    } else {
        setStyleSheet(QStringLiteral("QDialog[swooframeGlassDialog=\"true\"] {background:transparent;}"));
    }
}

void GlassDialog::enableGlassWindowFrame(QWidget* captionBar, bool resizable) {
    captionBar_ = captionBar;
    resizableFrame_ = resizable;
    frameStyled_ = false;
    setThemedCaption(true);
    if (captionBar_) {
        setWindowFlag(Qt::FramelessWindowHint, true);
    }
}

void GlassDialog::setGlassEffect(const QString& effect) {
    setGlassAppearance(effect, accentColor_, dark_);
}

void GlassDialog::setGlassAppearance(const QString& effect, const QColor& accent, std::optional<bool> dark) {
    const bool prevDark = isEffectiveAppDark(dark_);
    const bool nextDark = isEffectiveAppDark(dark);
    const bool prevFrosted = isFrostedGlassEffect(effect_);
    const bool nextFrosted = isFrostedGlassEffect(effect);
    const bool sameInputs = (effect_ == effect && accentColor_ == accent && dark_ == dark);
    if (sameInputs) return;
    const bool backdropChanged = (prevFrosted != nextFrosted) || (prevDark != nextDark);
    const bool styleChanged = backdropChanged || (accentColor_ != accent);
    effect_ = effect;
    accentColor_ = accent;
    dark_ = dark;
    if (styleChanged && manageRootStylesheet_) {
        const QString nextStyle = buildGlassStylesheet(accentColor_, dark_, effect_);
        if (styleSheet() != nextStyle) setStyleSheet(nextStyle);
    }
    onGlassAppearanceChanged();
    if (isVisible() && backdropChanged) refreshNativeBackdrop();
    update();
}

bool GlassDialog::usesDirectNativeGlass() const noexcept {
    return nativeBackdropEnabled_
        && windowFlags().testFlag(Qt::FramelessWindowHint)
        && QApplication::instance()
        && QGuiApplication::platformName() != QStringLiteral("offscreen")
        && queryWindowsBuildNumber() >= 22000
        && isFrostedGlassEffect(effect_)
        && !isSystemHighContrastEnabled();
}

qreal GlassDialog::glassCornerRadius() const noexcept {
    if (isMaximized() || queryWindowsBuildNumber() >= 22000) return 0.0;
    return windowFlags().testFlag(Qt::FramelessWindowHint) ? 12.0 : 0.0;
}

void GlassDialog::paintEvent(QPaintEvent* /*event*/) {
    QPainter painter(this);
    if (usesDirectNativeGlass()) {
        const bool isDark = isEffectiveAppDark(dark_);
        const UiSurfaceTokens t = deriveSurfaceTokens(accentColor_, isDark, true);
        QColor top = t.windowTop;
        QColor bottom = t.windowBottom;
        top.setAlpha(isDark ? 168 : 162);
        bottom.setAlpha(isDark ? 158 : 150);
        const QRectF area(rect());
        QLinearGradient base(area.topLeft(), area.bottomRight());
        base.setColorAt(0.0, top);
        base.setColorAt(1.0, bottom);
        painter.fillRect(area, base);
        if (t.windowGlow.alpha() > 0) {
            QColor glow = t.windowGlow;
            glow.setAlpha(std::min(glow.alpha(), isDark ? 72 : 76));
            const QPointF center(area.left() + area.width() * (isDark ? 0.86 : 0.78),
                                 area.top() + area.height() * (isDark ? 1.08 : 1.22));
            QRadialGradient wash(center, std::max(area.width(), area.height()) * 0.72);
            wash.setColorAt(0.0, glow);
            wash.setColorAt(1.0, QColor(glow.red(), glow.green(), glow.blue(), 0));
            painter.fillRect(area, wash);
        }
        return;
    }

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
    if (captionBar_ && !frameStyled_) {
        frameStyled_ = applyGlassFrameWindowStyle(this, resizableFrame_);
    }
    refreshNativeBackdrop();
}

void GlassDialog::changeEvent(QEvent* event) {
    QDialog::changeEvent(event);
    if (event && event->type() == QEvent::WindowStateChange && captionBar_ && isVisible()) {
        refreshNativeBackdrop();
    }
}

bool GlassDialog::nativeEvent(const QByteArray& eventType, void* message, qintptr* result) {
    if (captionBar_ && handleGlassFrameNativeEvent(this, captionBar_, resizableFrame_, eventType, message, result)) {
        return true;
    }
    return QDialog::nativeEvent(eventType, message, result);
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

}  // namespace swooframe::ui
