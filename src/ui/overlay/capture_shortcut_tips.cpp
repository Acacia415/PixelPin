#include "ui/overlay/capture_shortcut_tips.hpp"

#include <algorithm>
#include <array>
#include <cmath>

#include <QFontMetricsF>
#include <QPainter>

#include "ui/foundation/theme_manager.hpp"
#include "ui/overlay/capture_session.hpp"
#include "ui/overlay/overlay_screen_widget.hpp"
#include "ui/toolbar/capture_main_toolbar.hpp"

namespace pixelpin::ui {
namespace {

constexpr int padX = 10, padY = 8, rowHeight = 22, keyHeight = 17, cornerMargin = 10;
constexpr int keyPad = 5, columnGap = 12;

}  // namespace

CaptureShortcutTips::CaptureShortcutTips(OverlayScreenWidget* owner)
    : QWidget(owner), keyFont_(labelFont(8.5, true)), textFont_(labelFont(9)) {
    setObjectName(QStringLiteral("shortcutTipsWidget"));
    setAccessibleName(QStringLiteral("快捷键提示"));
    setFocusPolicy(Qt::NoFocus);
    setAttribute(Qt::WA_TransparentForMouseEvents);
    animation_.setDuration(220);
    animation_.setEasingCurve(QEasingCurve::OutCubic);
    connect(&animation_, &QVariantAnimation::valueChanged, this, [this](const QVariant& value) {
        move(value.toPoint());
    });
    hide();
}

std::vector<CaptureShortcutTips::Row> CaptureShortcutTips::rowsFor(const OverlayScreenWidget& overlay) {
    const auto& session = *overlay.session();
    const auto& cfg = session.settings();
    if (session.isDrawingPolygon()) {
        return {
            {{QStringLiteral("左键")}, QStringLiteral("添加多边形顶点")},
            {{QStringLiteral("双击"), QStringLiteral("右键"), QStringLiteral("Enter")}, QStringLiteral("完成闭合多边形选区")},
            {{QStringLiteral("Backspace")}, QStringLiteral("撤销上一个顶点")},
            {{QStringLiteral("G")}, QStringLiteral("切换回矩形截图")},
            {{QStringLiteral("Esc")}, QStringLiteral("取消多边形 / 退出截图")}
        };
    }

    const QStringList arrows{QStringLiteral("↑"), QStringLiteral("↓"), QStringLiteral("←"), QStringLiteral("→")};
    std::vector<Row> rows;
    if (!session.selection()) {
        rows.push_back({arrows, QStringLiteral("微调光标位置")});
        if (cfg.element_detection == 2 && (cfg.capture_wheel_functions & 1))
            rows.push_back({{QStringLiteral("滚轮")}, QStringLiteral("切换父/子界面元素")});
        if (session.hasCaptureAreaHistory())
            rows.push_back({{QStringLiteral("R"), QStringLiteral("Shift+R")}, QStringLiteral("使用历史截图区域")});
        if (cfg.capture_auxiliary_timing == 1)
            rows.push_back({{QStringLiteral("Alt")}, QStringLiteral("显示/隐藏辅助线")});
        rows.push_back({{QStringLiteral("G")}, QStringLiteral("多边形截图模式")});
        rows.push_back({{QStringLiteral("Ctrl+A")}, QStringLiteral("选中当前屏 / 全屏")});
        rows.push_back({{QStringLiteral("Esc")}, QStringLiteral("退出截图")});
        return rows;
    }

    const bool marking = !session.canvasBridge().activeToolSlot().isEmpty();
    if (marking) {
        rows.push_back({{QStringLiteral("Ctrl+Z"), QStringLiteral("Ctrl+Y")}, QStringLiteral("撤销 / 重做标注")});
        rows.push_back({{QStringLiteral("Ctrl+Shift+Z")}, QStringLiteral("清空全部标注")});
    } else {
        rows.push_back({arrows, QStringLiteral("移动选区（Ctrl 扩展 / Shift 收缩）")});
        if (cfg.capture_wheel_functions & 2)
            rows.push_back({{QStringLiteral("滚轮")}, QStringLiteral("调整选区大小")});
    }
    rows.push_back({{QStringLiteral("Space")}, QStringLiteral("显示/隐藏工具栏")});
    rows.push_back({{QStringLiteral("Ctrl+T")}, QStringLiteral("贴图到屏幕")});
    rows.push_back({{QStringLiteral("Ctrl+C"), QStringLiteral("Enter")}, QStringLiteral("复制截图")});
    if (!marking) rows.push_back({{QStringLiteral("Ctrl+S")}, QStringLiteral("保存截图")});
    return rows;
}

qreal CaptureShortcutTips::keyWidth(const QStringList& keys) const {
    const QFontMetricsF keyMetrics(keyFont_), textMetrics(textFont_);
    qreal width = std::max<qsizetype>(0, keys.size() - 1) * textMetrics.horizontalAdvance(QStringLiteral(" / "));
    for (const auto& key : keys) width += keyMetrics.horizontalAdvance(key) + 2 * keyPad;
    return width;
}

void CaptureShortcutTips::hidePanel() {
    animation_.stop();
    target_ = {};
    hide();
}

void CaptureShortcutTips::sync(const OverlayScreenWidget& overlay) {
    const auto* session = overlay.session();
    if (!session || !session->isActive() || session->isModalOpen() || session->canvasBridge().hasInlineTextEditor() ||
        !session->settings().capture_shortcut_tips) {
        hidePanel();
        return;
    }

    const auto cursorPosition = session->cursorPosition();
    const auto& windows = session->screenWindows();
    const auto owner = std::ranges::find_if(windows, [cursorPosition](const auto& window) {
        return window->displayGeometry().physical.contains(cursorPosition);
    });
    const auto* tipsOwner = owner != windows.end() ? owner->get() : windows.empty() ? nullptr : windows.front().get();
    if (tipsOwner != &overlay) { hidePanel(); return; }

    auto rows = rowsFor(overlay);
    const bool changed = rows_ != rows;
    if (changed) {
        rows_ = std::move(rows);
        qreal maxLabel = 0;
        maxKeys_ = 0;
        const QFontMetricsF textMetrics(textFont_);
        for (const auto& row : rows_) {
            maxKeys_ = std::max(maxKeys_, keyWidth(row.keys));
            maxLabel = std::max(maxLabel, textMetrics.horizontalAdvance(row.label));
        }
        panelSize_ = {int(std::ceil(2 * padX + maxKeys_ + columnGap + maxLabel)),
                      2 * padY + rowHeight * int(rows_.size())};
    }
    const QSize panel = panelSize_;
    const int right = overlay.width() - cornerMargin - panel.width();
    const int bottom = overlay.height() - cornerMargin - panel.height();
    if (right < cornerMargin || bottom < cornerMargin) { hidePanel(); return; }

    const auto local = overlay.displayGeometry().physicalToLocal(cursorPosition);
    const QPoint cursor(int(std::nearbyint(local.x)), int(std::nearbyint(local.y)));
    QRect obstacles[3]{};
    if (const auto selection = session->selection()) {
        if (const auto clip = selection->intersection(overlay.displayGeometry().physical)) {
            const auto visible = overlay.displayGeometry().localRect(*clip);
            obstacles[0] = QRect(int(std::nearbyint(visible.x)), int(std::nearbyint(visible.y)),
                                 std::max(1, int(std::nearbyint(visible.width))),
                                 std::max(1, int(std::nearbyint(visible.height))));
        }
        obstacles[1] = overlay.currentInfoPillRect().toAlignedRect();
    }
    if ((session->selection() || session->isDragging()) && overlay.toolbar()->isVisible())
        obstacles[2] = overlay.toolbar()->geometry();
    const std::array corners{QPoint(cornerMargin, bottom), QPoint(cornerMargin, cornerMargin),
                             QPoint(right, cornerMargin), QPoint(right, bottom)};
    QRect next;
    for (const auto& corner : corners) {
        const QRect candidate(corner, panel);
        if (!candidate.contains(cursor) && !std::ranges::any_of(obstacles, [&](const QRect& other) {
                return candidate.intersects(other);
            })) {
            next = candidate;
            break;
        }
    }
    if (!next.isValid()) { hidePanel(); return; }
    if (!changed && target_ == next && !isHidden()) return;
    animation_.stop();
    target_ = next;
    if (!changed && !isHidden() && size() == panel && session->settings().capture_switch_animation && pos() != next.topLeft()) {
        animation_.setStartValue(pos());
        animation_.setEndValue(next.topLeft());
        animation_.start();
    } else {
        setGeometry(next);
        show();
        update();
    }
    raise();
}

void CaptureShortcutTips::paintEvent(QPaintEvent*) {
    if (rows_.empty()) return;
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor(0, 0, 0, 200));
    painter.drawRoundedRect(QRectF(rect()), 8, 8);
    const QFontMetricsF keyMetrics(keyFont_), textMetrics(textFont_);
    const QString separator = QStringLiteral(" / ");
    const qreal separatorWidth = textMetrics.horizontalAdvance(separator);
    const qreal descX = padX + maxKeys_ + columnGap;

    int y = padY;
    for (const auto& row : rows_) {
        qreal x = padX + maxKeys_ - keyWidth(row.keys);
        bool first = true;
        for (const auto& key : row.keys) {
            if (!first) {
                painter.setFont(textFont_);
                painter.setPen(QColor(220, 220, 220));
                painter.drawText(QRectF(x, y, separatorWidth, rowHeight), Qt::AlignCenter, separator);
                x += separatorWidth;
            }
            first = false;
            const qreal width = keyMetrics.horizontalAdvance(key) + 2 * keyPad;
            const QRectF cap(x, y + (rowHeight - keyHeight) * 0.5, width, keyHeight);
            painter.setPen(Qt::NoPen);
            painter.setBrush(QColor(QStringLiteral("#ebebec")));
            painter.drawRoundedRect(cap, 3, 3);
            painter.setFont(keyFont_);
            painter.setPen(Qt::black);
            painter.drawText(cap, Qt::AlignCenter, key);
            x += width;
        }
        painter.setFont(textFont_);
        painter.setPen(Qt::white);
        painter.drawText(QRectF(descX, y, width() - descX - padX, rowHeight), Qt::AlignVCenter | Qt::AlignLeft, row.label);
        y += rowHeight;
    }
}

void OverlayScreenWidget::syncShortcutTipsPlacement() {
    shortcutTips_->sync(*this);
    ensureMagnifierHighestZOrder();
}

}  // namespace pixelpin::ui
