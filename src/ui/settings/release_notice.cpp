#include "release_update_progress_dialog.hpp"

#include <QApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QScreen>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

#include "ui/foundation/theme_manager.hpp"
#include "ui/foundation/ui_theme_tokens.hpp"

namespace swooframe::ui {

void showReleaseNotice(const QString& message, bool success) {
    auto* screen = QGuiApplication::primaryScreen();
    if (!screen) return;
    auto* notice = new GlassDialog(nullptr, qApp->property("glassEffect").toString(),
                                   qApp->property("themeAccentColor").value<QColor>(), isEffectiveAppDark());
    notice->setObjectName(QStringLiteral("releaseNotice"));
    notice->setWindowFlags(Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint
                           | Qt::WindowDoesNotAcceptFocus);
    notice->setAttribute(Qt::WA_ShowWithoutActivating);
    notice->setAttribute(Qt::WA_DeleteOnClose);
    notice->setWindowTitle(QStringLiteral("Swooframe 更新"));
    const QRect bounds = screen->availableGeometry().adjusted(16, 16, -16, -16);
    notice->setFixedWidth(qMin(bounds.width(), 352));
    const auto tokens = resolveWidgetSurfaceTokens(notice);
    auto* row = new QHBoxLayout(notice);
    row->setContentsMargins(18, 16, 12, 16);
    row->setSpacing(12);
    auto* logo = new QLabel(notice);
    logo->setPixmap(appIcon().pixmap(QSize(38, 38), notice->devicePixelRatioF()));
    row->addWidget(logo);
    auto* text = new QVBoxLayout();
    text->setSpacing(4);
    auto* title = new QLabel(success ? QStringLiteral("Swooframe 已更新") : QStringLiteral("Swooframe 更新未完成"), notice);
    title->setStyleSheet(QStringLiteral("font-size:16px; font-weight:600; color:%1;")
                             .arg(colorToCssRgba(success ? tokens.textPrimary : tokens.dangerFg)));
    text->addWidget(title);
    auto* detail = new QLabel(message, notice);
    detail->setWordWrap(true);
    detail->setTextFormat(Qt::PlainText);
    text->addWidget(detail);
    row->addLayout(text, 1);
    auto* close = new QToolButton(notice);
    close->setAccessibleName(QStringLiteral("关闭提醒"));
    close->setText(QStringLiteral("×"));
    close->setStyleSheet(QStringLiteral("QToolButton {padding: 2px 6px; font-size:16px;}"));
    QObject::connect(close, &QToolButton::clicked, notice, &QDialog::close);
    row->addWidget(close, 0, Qt::AlignTop);
    notice->adjustSize();
    notice->move(bounds.right() - notice->width() + 1, bounds.bottom() - notice->height() + 1);
    notice->show();
    QTimer::singleShot(8000, notice, &QDialog::close);
}

}  // namespace swooframe::ui
