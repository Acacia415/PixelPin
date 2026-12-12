#include "ui/foundation/dwm_glass_helper.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <random>

#include <QApplication>
#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>
#include <QPalette>
#include <QPen>
#include <QPixmap>
#include <QRadialGradient>

#include "ui/foundation/theme_manager.hpp"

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
    const uint32_t tint = isDark ? 0x3824201EU : 0x22FCFBF9U;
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

QString buildGlassStylesheet(const QColor& accentColor, std::optional<bool> dark, const QString& effect) {
    ensureFoundationIconsInitialized();
    QColor effectiveAccent = accentColor;
    if (!effectiveAccent.isValid()) {
        if (const auto* app = qobject_cast<QApplication*>(QApplication::instance())) {
            effectiveAccent = app->palette().color(QPalette::Highlight);
        }
        if (!effectiveAccent.isValid()) {
            effectiveAccent = QColor(QLatin1StringView(kDefaultThemeColorHex));
        }
    }
    const bool isDark = isEffectiveAppDark(dark);
    const bool frosted = isFrostedGlassEffect(effect);
    const AccentTokens tokens = deriveAccentTokens(effectiveAccent, isDark);

    QString tmpl = QStringLiteral(R"(
QDialog#glassDialog {background:transparent;}
QWidget {color:__FG__; font-size:14px;}
QLabel {background:transparent;}
QLineEdit, QComboBox, QSpinBox, QTextBrowser {background:__CTRL_BG__; color:__FG__; border:1px solid __CTRL_BORDER__; border-radius:5px; padding:5px 8px;}
QComboBox {padding-right:24px;}
/* Align the Qt 6.8 spin editor's text with the original two-pixel inset. */
QDialog#glassDialog QSpinBox {padding-left:-1px; padding-right:24px;}
QDialog#glassDialog QSpinBox::up-button {subcontrol-origin:border; subcontrol-position:top right; width:18px; margin:1px 1px 0 0; border:0; background:transparent;}
QDialog#glassDialog QSpinBox::down-button {subcontrol-origin:border; subcontrol-position:bottom right; width:18px; margin:0 1px 1px 0; border:0; background:transparent;}
QDialog#glassDialog QSpinBox::up-arrow {image:url(":/pixelpin/ui/icons/spin-up.svg"); width:8px; height:5px;}
QDialog#glassDialog QSpinBox::down-arrow {image:url(":/pixelpin/ui/icons/spin-down.svg"); width:8px; height:5px;}
QPushButton {background:__CTRL_BG__; color:__FG__; border:1px solid __CTRL_BORDER__; border-radius:5px; padding:6px 12px;}
QPushButton:hover {background:__HOVER_BG__; border-color:__ACCENT__;}
QPushButton:disabled {color:__DIS_FG__; background:__DIS_BG__;}
QComboBox QAbstractItemView {background:__POPUP_BG__; color:__FG__; selection-background-color:__SELECTED_BG__; selection-color:__SEL_FG__;}
QCheckBox {background:transparent; spacing:7px;}
QScrollArea, QStackedWidget {background:transparent; border:0;}
QScrollArea > QWidget > QWidget {background:transparent;}
QListWidget#settingsNavigation {background:__NAV_BG__; border:0; outline:0; padding:0;}
QListWidget#settingsNavigation::item {padding:8px 7px; border-radius:6px; margin:3px 0 3px 6px; color:__FG__;}
QListWidget#settingsNavigation::item:hover {background:__HOVER_BG__;}
QListWidget#settingsNavigation::item:selected {background:__ACCENT__; color:white;}
QWidget#settingsSidebar {background:__SIDEBAR_BG__; border-right:1px solid __SIDEBAR_BORDER__;}
QFrame#settingsSeparator {background:__SEP_BG__; border:0; margin-left:8px; margin-right:8px;}
QPushButton#restoreSettings {background:__RESTORE_BG__; color:white; border:0; padding:6px 3px;}
QPushButton#restoreSettings:hover {background:__RESTORE_HOVER__;}
)");

    tmpl.replace(QStringLiteral("__ACCENT__"), tokens.accent)
        .replace(QStringLiteral("__HOVER_BG__"), tokens.hoverBg)
        .replace(QStringLiteral("__SELECTED_BG__"), tokens.selectedBg)
        .replace(QStringLiteral("__FG__"), isDark ? QStringLiteral("#e8eaed") : QStringLiteral("#202020"))
        .replace(QStringLiteral("__DIS_FG__"), isDark ? QStringLiteral("#757980") : QStringLiteral("#999"))
        .replace(QStringLiteral("__DIS_BG__"), isDark ? QStringLiteral("#242528") : QStringLiteral("rgba(245,245,245,190)"))
        .replace(QStringLiteral("__POPUP_BG__"), isDark ? QStringLiteral("#242528") : QStringLiteral("white"))
        .replace(QStringLiteral("__SEL_FG__"), isDark ? QStringLiteral("#ffffff") : QStringLiteral("#202020"))
        .replace(QStringLiteral("__RESTORE_BG__"), isDark ? QStringLiteral("#d95358") : QStringLiteral("#ff666b"))
        .replace(QStringLiteral("__RESTORE_HOVER__"), isDark ? QStringLiteral("#e8666b") : QStringLiteral("#ff8085"))
        .replace(QStringLiteral("__CTRL_BG__"), isDark ? (frosted ? QStringLiteral("rgba(44,46,52,192)") : QStringLiteral("rgba(44,45,49,255)")) : (frosted ? QStringLiteral("rgba(255,255,255,208)") : QStringLiteral("rgba(255,255,255,255)")))
        .replace(QStringLiteral("__CTRL_BORDER__"), isDark ? (frosted ? QStringLiteral("rgba(255,255,255,34)") : QStringLiteral("#44474e")) : (frosted ? QStringLiteral("rgba(0,0,0,26)") : QStringLiteral("#dcdcdc")))
        .replace(QStringLiteral("__NAV_BG__"), frosted ? QStringLiteral("transparent") : (isDark ? QStringLiteral("#242528") : QStringLiteral("white")))
        .replace(QStringLiteral("__SIDEBAR_BG__"), isDark ? (frosted ? QStringLiteral("rgba(36,37,40,148)") : QStringLiteral("#242528")) : (frosted ? QStringLiteral("rgba(255,255,255,134)") : QStringLiteral("white")))
        .replace(QStringLiteral("__SIDEBAR_BORDER__"), isDark ? (frosted ? QStringLiteral("rgba(255,255,255,26)") : QStringLiteral("#36383e")) : (frosted ? QStringLiteral("rgba(255,255,255,180)") : QStringLiteral("#eaeaea")))
        .replace(QStringLiteral("__SEP_BG__"), isDark ? (frosted ? QStringLiteral("rgba(255,255,255,22)") : QStringLiteral("#36383e")) : (frosted ? QStringLiteral("rgba(0,0,0,18)") : QStringLiteral("#eaeaea")));
    return tmpl;
}

void paintGlass(
    QPainter& painter, const QRectF& rect, const QString& effect,
    qreal radius, bool card, std::optional<bool> dark) {
    if (rect.isEmpty()) {
        return;
    }
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, true);
    const bool isDark = isEffectiveAppDark(dark);
    const bool frosted = isFrostedGlassEffect(effect);
    const qreal r = std::max(0.0, radius);
    const QRectF area = (r <= 0.0) ? rect : rect.adjusted(0.5, 0.5, -0.5, -0.5);

    QLinearGradient base(area.topLeft(), area.bottomRight());
    if (!frosted) {
        if (isDark) {
            const int c0 = card ? 40 : 30;
            const int c1 = card ? 36 : 26;
            base.setColorAt(0.0, QColor(c0, c0 + 1, c0 + 4, 255));
            base.setColorAt(1.0, QColor(c1, c1 + 1, c1 + 4, 255));
            painter.setPen(QPen(QColor(80, 86, 98, card ? 90 : 120), 1.0));
        } else {
            const int endVal = card ? 255 : 243;
            base.setColorAt(0.0, QColor(255, 255, 255, 255));
            base.setColorAt(1.0, QColor(endVal, endVal, endVal, 255));
            painter.setPen(QPen(QColor(218, 226, 236, card ? 65 : 110), 1.0));
        }
        painter.setBrush(base);
        (r <= 0.0) ? painter.fillRect(area, base) : painter.drawRoundedRect(area, r, r);
        painter.restore();
        return;
    }

    QPen outerPen;
    if (isDark) {
        base.setColorAt(0.0, card ? QColor(48, 51, 58, 176) : QColor(30, 32, 38, 146));
        base.setColorAt(1.0, card ? QColor(38, 41, 48, 158) : QColor(24, 26, 32, 134));
        outerPen = QPen(card ? QColor(15, 17, 22, 110) : QColor(70, 76, 88, 95), 1.0);
    } else if (card) {
        base.setColorAt(0.0, QColor(255, 255, 255, 172));
        base.setColorAt(0.55, QColor(253, 254, 255, 156));
        base.setColorAt(1.0, QColor(248, 250, 253, 144));
        outerPen = QPen(QColor(150, 162, 178, 72), 1.0);
    } else {
        base.setColorAt(0.0, QColor(250, 251, 253, 118));
        base.setColorAt(1.0, QColor(242, 245, 250, 106));
        outerPen = QPen(QColor(185, 195, 210, 88), 1.0);
    }

    painter.setPen(r <= 0.0 ? QPen(Qt::NoPen) : outerPen);
    painter.setBrush(base);
    (r <= 0.0) ? painter.fillRect(area, base) : painter.drawRoundedRect(area, r, r);

    QPainterPath clip;
    (r <= 0.0) ? clip.addRect(area) : clip.addRoundedRect(area, r, r);
    painter.setClipPath(clip);

    QRadialGradient glow(area.topLeft(), std::max(area.width(), area.height()) * 0.85);
    glow.setColorAt(0.0, QColor(255, 255, 255, isDark ? (card ? 18 : 12) : (card ? 58 : 36)));
    glow.setColorAt(1.0, QColor(255, 255, 255, 0));
    painter.fillRect(area, glow);

    if (r > 0.0 && area.width() > 4.0 && area.height() > 4.0) {
        QLinearGradient sheen(area.topLeft(), area.bottomRight());
        sheen.setColorAt(0.0, QColor(255, 255, 255, isDark ? (card ? 62 : 42) : (card ? 232 : 195)));
        sheen.setColorAt(0.45, QColor(255, 255, 255, isDark ? 18 : 105));
        sheen.setColorAt(1.0, QColor(255, 255, 255, isDark ? (card ? 32 : 20) : (card ? 165 : 125)));
        painter.setBrush(Qt::NoBrush);
        painter.setPen(QPen(sheen, 1.0));
        const QRectF inner = area.adjusted(1.0, 1.0, -1.0, -1.0);
        painter.drawRoundedRect(inner, std::max(1.0, r - 1.0), std::max(1.0, r - 1.0));
    }
    painter.restore();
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

void paintFrostedOverlayPanel(
    QPainter& painter, const QImage& backdropImage, const QRect& sourceRect,
    const QRectF& localRect, const QString& effect, qreal radius, std::optional<bool> dark) {
    if (localRect.isEmpty()) {
        return;
    }
    if (isFrostedGlassEffect(effect) && !backdropImage.isNull()) {
        const QRect clipped = sourceRect.intersected(backdropImage.rect());
        if (clipped.width() >= 2 && clipped.height() >= 2) {
            const QRect padded = clipped.adjusted(-24, -24, 24, 24).intersected(backdropImage.rect());
            const QImage blurredFull = blurImagePatch(backdropImage.copy(padded));
            const QRect sub(clipped.x() - padded.x(), clipped.y() - padded.y(), clipped.width(), clipped.height());
            const QImage patch = blurredFull.copy(sub.intersected(blurredFull.rect()));
            painter.save();
            painter.setRenderHint(QPainter::Antialiasing, true);
            painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
            QPainterPath clip;
            const QRectF area = localRect.adjusted(0.5, 0.5, -0.5, -0.5);
            clip.addRoundedRect(area, radius, radius);
            painter.setClipPath(clip);
            painter.drawImage(area, patch);
            painter.restore();
        }
    }
    paintGlass(painter, localRect, effect, radius, true, dark);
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
    const bool frosted = isFrostedGlassEffect(effect);
    const int osBuild = queryWindowsBuildNumber();

    const int cornerRound = 2;
    ::DwmSetWindowAttribute(hwnd, 33, &cornerRound, sizeof(cornerRound));
    const BOOL darkAttr = isDark ? TRUE : FALSE;
    ::DwmSetWindowAttribute(hwnd, 20, &darkAttr, sizeof(darkAttr));

    const bool isFrameless = widget->windowFlags().testFlag(Qt::FramelessWindowHint);
    if (themedCaption && !isFrameless) {
        const QColor capBg(isDark ? QStringLiteral("#1e1e20") : QStringLiteral("#f3f3f3"));
        const QColor capFg(isDark ? QStringLiteral("#e8eaed") : QStringLiteral("#202020"));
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
        && isFrostedGlassEffect(effect_);
    const qreal radius = glassCornerRadius();
    QPainterPath clip;
    if (legacyFrosted) {
        painter.setRenderHint(QPainter::Antialiasing, true);
        clip.addRoundedRect(QRectF(rect()), radius, radius);
        painter.fillPath(clip, isEffectiveAppDark(dark_) ? QColor(32, 34, 39, 84) : QColor(245, 248, 252, 84));
    }
    paintGlass(painter, QRectF(rect()), effect_, radius, false, dark_);
    if (legacyFrosted) {
        painter.setClipPath(clip);
        painter.setOpacity(0.03);
        painter.drawTiledPixmap(rect(), legacyNoisePixmap());
    }
}
void GlassDialog::showEvent(QShowEvent* event) { QDialog::showEvent(event); refreshNativeBackdrop(); }
void GlassDialog::refreshNativeBackdrop() { nativeBackdropEnabled_ = applyNativeBackdrop(this, effect_, dark_, themedCaption_); }

GlassCard::GlassCard(QWidget* parent, QString effect, std::optional<bool> dark)
    : QFrame(parent), effect_(std::move(effect)), dark_(dark) {}
void GlassCard::setGlassEffect(const QString& effect) { setGlassAppearance(effect, dark_); }
void GlassCard::setGlassAppearance(const QString& effect, std::optional<bool> dark) {
    if (effect_ == effect && dark_ == dark) return;
    effect_ = effect;
    dark_ = dark;
    update();
}
void GlassCard::paintEvent(QPaintEvent* /*event*/) { QPainter p(this); paintGlass(p, QRectF(rect()), effect_, 12.0, true, dark_); }

}  // namespace pixelpin::ui
