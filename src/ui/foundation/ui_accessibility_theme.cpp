#include "ui/foundation/ui_theme_tokens.hpp"

#include <iterator>

#include <QApplication>
#include <QEvent>
#include <QPalette>
#include <QScopeGuard>
#include <QWidget>

#include "ui/foundation/dwm_glass_helper.hpp"

#ifdef _WIN32
#include <windows.h>
#include <roapi.h>
#include <windows.ui.viewmanagement.h>
#include <winstring.h>
#include <wrl/client.h>
#endif

namespace swooframe::ui {

QColor queryWindowsControlAccent(Qt::ColorScheme scheme) {
#ifdef _WIN32
    static int cachedScheme = -1;
    static QColor cachedColor;
    const int key = static_cast<int>(scheme);
    if (cachedScheme == key) return cachedColor;

    using namespace ABI::Windows::UI::ViewManagement;
    using Microsoft::WRL::ComPtr;

    const HRESULT apartment = RoInitialize(RO_INIT_SINGLETHREADED);
    if (FAILED(apartment) && apartment != RPC_E_CHANGED_MODE) return {};
    const auto releaseApartment = qScopeGuard([apartment] {
        if (SUCCEEDED(apartment)) RoUninitialize();
    });

    constexpr wchar_t className[] = L"Windows.UI.ViewManagement.UISettings";
    HSTRING_HEADER header{};
    HSTRING name = nullptr;
    if (FAILED(WindowsCreateStringReference(className, UINT32(std::size(className) - 1), &header, &name))) return {};
    ComPtr<IInspectable> instance;
    if (FAILED(RoActivateInstance(name, instance.GetAddressOf()))) return {};
    ComPtr<IUISettings3> settings;
    if (FAILED(instance.As(&settings))) return {};

    const auto role = scheme == Qt::ColorScheme::Dark ? UIColorType_AccentLight2 : UIColorType_AccentDark1;
    ABI::Windows::UI::Color accent{};
    if (FAILED(settings->GetColorValue(role, &accent))) return {};
    cachedScheme = key;
    cachedColor = QColor(accent.R, accent.G, accent.B, accent.A);
    return cachedColor;
#else
    (void)scheme;
    return {};
#endif
}

UiSurfaceTokens buildHighContrastSurfaceTokens(const QPalette& pal, bool dark) {
    UiSurfaceTokens t;
    t.dark = dark;
    t.frosted = false;
    t.highContrast = true;

    const QColor win = pal.color(QPalette::Window);
    const QColor base = pal.color(QPalette::Base);
    const QColor btn = pal.color(QPalette::Button);
    const QColor text = pal.color(QPalette::WindowText);
    const QColor btnText = pal.color(QPalette::ButtonText);
    const QColor hi = pal.color(QPalette::Highlight);
    const QColor hiText = pal.color(QPalette::HighlightedText);
    const QColor disText = pal.color(QPalette::Disabled, QPalette::Text);

    t.accent = hi;
    t.accentHover = hi;
    t.focusRing = contrastRatio(hi, win) >= 3.0 ? hi : text;

    t.windowTop = win;
    t.windowBottom = win;
    t.windowGlow = QColor(0, 0, 0, 0);
    t.windowSolid = win;

    t.panelTop = win;
    t.panelBottom = win;
    t.panelBorder = text;
    t.panelInnerSheen = QColor(0, 0, 0, 0);
    t.panelOuterEdge = text;

    t.cardTop = base;
    t.cardBottom = base;
    t.cardBorder = text;
    t.cardInnerSheen = QColor(0, 0, 0, 0);

    t.sidebarBg = win;
    t.sidebarBorder = text;
    t.rowSeparator = text;
    t.toolbarSeparator = text;

    t.textPrimary = text;
    t.textSecondary = text;
    t.textDisabled = disText;
    t.iconPrimary = btnText;
    t.iconMuted = btnText;
    t.iconDisabled = disText;

    t.buttonHoverBg = hi;
    t.buttonHoverBorder = text;
    t.buttonPressedBg = hi;
    t.buttonPressedBorder = text;

    t.selectedBg = hi;
    t.selectedFg = hiText;
    t.selectedBorder = text;
    t.selectedHoverBg = hi;
    t.selectedHoverBorder = hiText;

    t.navSelectedBg = hi;
    t.navSelectedHoverBg = hi;
    t.navSelectedPressedBg = hi;
    t.navSelectedFg = hiText;

    t.controlTop = btn;
    t.controlBottom = btn;
    t.controlBorder = text;
    t.controlHoverBg = hi;
    t.controlHoverBorder = text;
    t.controlPressedBg = hi;
    t.controlDisabledBg = win;
    t.controlDisabledBorder = disText;

    t.popupBg = base;
    t.popupBorder = text;
    t.scrollHandle = text;

    t.sliderTrack = base;
    t.sliderFill = hi;
    t.sliderThumbBg = hiText;
    t.sliderThumbBorder = text;

    t.dangerBg = hi;
    t.dangerHoverBg = hi;
    t.dangerPressedBg = hi;
    t.dangerFg = hiText;

    t.checkUncheckedBg = base;
    t.checkUncheckedBorder = text;
    return t;
}

bool isSystemHighContrastEnabled() noexcept {
#ifdef _WIN32
    if (QApplication::instance() && QGuiApplication::platformName() == QStringLiteral("offscreen")) {
        return false;
    }
    HIGHCONTRASTW hc{};
    hc.cbSize = sizeof(hc);
    if (::SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(hc), &hc, 0) != FALSE) {
        return (hc.dwFlags & HCF_HIGHCONTRASTON) != 0;
    }
#endif
    return false;
}

bool isReducedMotionPreferred(
    std::optional<bool> systemAnimationsOverride, std::optional<bool> highContrastOverride) noexcept {
    if (highContrastOverride.value_or(isSystemHighContrastEnabled())) {
        return true;
    }
    if (systemAnimationsOverride.has_value()) {
        return !*systemAnimationsOverride;
    }
#ifdef _WIN32
    BOOL enabled = TRUE;
    if (::SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &enabled, 0) != FALSE) {
        return enabled == FALSE;
    }
#endif
    return true;
}

int resolveTransitionDurationMs(
    int preferredMs, std::optional<bool> reducedMotionOverride, std::optional<bool> highContrastOverride) noexcept {
    if (preferredMs <= 0) return 0;
    const bool highContrast = highContrastOverride.value_or(isSystemHighContrastEnabled());
    if (highContrast) return 0;
    const bool reduced = reducedMotionOverride.has_value()
        ? *reducedMotionOverride
        : isReducedMotionPreferred(std::nullopt, highContrast);
    return reduced ? 0 : preferredMs;
}

UiSurfaceTokens resolveWidgetSurfaceTokens(
    const QWidget* widget, std::optional<bool> darkOverride,
    const QString& effectOverride, const QColor& accentOverride) {
    const auto findWidgetProp = [widget](const char* name) -> QVariant {
        for (const QWidget* cur = widget; cur; cur = cur->parentWidget()) {
            const QVariant prop = cur->property(name);
            if (prop.isValid()) return prop;
        }
        return {};
    };
    std::optional<bool> effectiveDark = darkOverride;
    if (!effectiveDark.has_value()) {
        if (const QVariant prop = findWidgetProp("effectiveDarkMode"); prop.isValid()) {
            effectiveDark = prop.toBool();
        }
    }
    const bool dark = isEffectiveAppDark(effectiveDark);

    QString effect = effectOverride.trimmed();
    if (effect.isEmpty()) {
        effect = findWidgetProp("glassEffect").toString().trimmed();
    }
    if (effect.isEmpty() && QApplication::instance()) {
        effect = QApplication::instance()->property("glassEffect").toString().trimmed();
    }
    if (effect.isEmpty()) effect = QStringLiteral("liquid");
    const bool frosted = isFrostedGlassEffect(effect);

    QColor accent = accentOverride;
    if (!accent.isValid()) {
        if (const QVariant prop = findWidgetProp("themeAccent"); prop.isValid()) {
            accent = prop.value<QColor>();
        }
    }
    if (!accent.isValid()) {
        if (const auto* app = qobject_cast<QApplication*>(QApplication::instance())) {
            const QVariant prop = app->property("themeAccentColor");
            if (prop.isValid()) accent = prop.value<QColor>();
            if (!accent.isValid()) accent = app->palette().color(QPalette::Highlight);
        }
    }
    return deriveSurfaceTokens(accent, dark, frosted);
}

namespace {

bool isAppManagedThemeWindow(const QWidget* widget) {
    if (!widget || !widget->isWindow()) return false;
    if (widget->property("swooframeGlassDialog").toBool()) return false;
    if (widget->inherits("QComboBoxPrivateContainer")) return false;
    const QString name = widget->objectName();
    if (name == QLatin1StringView("overlayScreenWidget")
        || name == QLatin1StringView("captureToolbar")
        || name == QLatin1StringView("captureSecondaryBar")
        || name == QLatin1StringView("annotationSubBar")
        || name == QLatin1StringView("watermarkStylePopup")
        || name == QLatin1StringView("floatingBallWidget")
        || name == QLatin1StringView("fixedToolbarWidget")
        || name == QLatin1StringView("magnifierHud")
        || name == QLatin1StringView("pinWindow")) {
        return false;
    }
    return widget->styleSheet().isEmpty() || widget->property("swooframeManagedAppStyle").toBool();
}

void syncManagedWindowStyle(QWidget* widget, const QString& styleKey, const QString& stylesheet) {
    if (!isAppManagedThemeWindow(widget)) return;
    if (widget->property("swooframeAppliedThemeKey").toString() == styleKey
        && widget->property("swooframeManagedAppStyle").toBool()) {
        return;
    }
    widget->setProperty("swooframeManagedAppStyle", true);
    widget->setProperty("swooframeAppliedThemeKey", styleKey);
    if (widget->styleSheet() != stylesheet) {
        widget->setStyleSheet(stylesheet);
    }
}

class AppThemeStyleWatcher final : public QObject {
public:
    explicit AppThemeStyleWatcher(QApplication* app) : QObject(app), app_(app) {
        app_->installEventFilter(this);
    }

    void setThemeStylesheet(const QString& key, const QString& stylesheet) {
        key_ = key;
        stylesheet_ = stylesheet;
        for (QWidget* top : app_->topLevelWidgets()) {
            if (top && top->isVisible()) {
                syncManagedWindowStyle(top, key_, stylesheet_);
            }
        }
    }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override {
        if (!stylesheet_.isEmpty() && event
            && (event->type() == QEvent::Polish || event->type() == QEvent::Show)) {
            if (auto* w = qobject_cast<QWidget*>(watched); w && w->isWindow()) {
                syncManagedWindowStyle(w, key_, stylesheet_);
            }
        }
        return false;
    }

private:
    QApplication* app_ = nullptr;
    QString key_;
    QString stylesheet_;
};

}  // namespace

void applyManagedAppStylesheet(QApplication& app, const QString& styleKey, const QString& stylesheet) {
    auto* raw = app.findChild<QObject*>(QStringLiteral("swooframeAppThemeStyleWatcher"), Qt::FindDirectChildrenOnly);
    auto* watcher = static_cast<AppThemeStyleWatcher*>(raw);
    if (!watcher) {
        watcher = new AppThemeStyleWatcher(&app);
        watcher->setObjectName(QStringLiteral("swooframeAppThemeStyleWatcher"));
    }
    watcher->setThemeStylesheet(styleKey, stylesheet);
}

}  // namespace swooframe::ui
