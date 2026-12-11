#pragma once

#include <algorithm>
#include <limits>

#include <QSize>

namespace pixelpin::ui {

class ImageResizeState {
public:
    explicit ImageResizeState(QSize original, bool locked = false)
        : original_(original.expandedTo(QSize(1, 1))) {
        reset();
        setLocked(locked);
    }

    [[nodiscard]] QSize values() const noexcept { return values_; }
    [[nodiscard]] int maximum() const noexcept { return percent_ ? 1000 : 99999; }
    [[nodiscard]] bool percent() const noexcept { return percent_; }
    [[nodiscard]] QSize pixels() const noexcept {
        if (!percent_) return values_;
        return {scale(original_.width(), values_.width()), scale(original_.height(), values_.height())};
    }

    void setLocked(bool locked) {
        if (locked && !locked_) {
            const QSize size = pixels();
            ratio_ = static_cast<double>(size.width()) / size.height();
        }
        locked_ = locked;
    }

    void setPercent(bool percent) {
        if (percent == percent_) return;
        const QSize previous = pixels();
        percent_ = percent;
        values_ = percent
            ? QSize(bound(qRound(100.0 * previous.width() / original_.width())),
                    bound(qRound(100.0 * previous.height() / original_.height())))
            : QSize(bound(previous.width()), bound(previous.height()));
    }

    void setWidth(int value) {
        values_.setWidth(bound(value));
        if (locked_) values_.setHeight(bound(percent_ ? values_.width() : qRound64(values_.width() / ratio_)));
    }

    void setHeight(int value) {
        values_.setHeight(bound(value));
        if (locked_) values_.setWidth(bound(percent_ ? values_.height() : qRound64(values_.height() * ratio_)));
    }

    void reset() {
        values_ = percent_ ? QSize(100, 100) : QSize(bound(original_.width()), bound(original_.height()));
    }

private:
    [[nodiscard]] int bound(qint64 value) const noexcept { return static_cast<int>(std::clamp<qint64>(value, 1, maximum())); }
    [[nodiscard]] static int scale(int pixels, int percent) noexcept {
        return static_cast<int>(std::clamp<qint64>(qRound64(pixels * (percent / 100.0)), 1,
                                                  std::numeric_limits<int>::max()));
    }

    QSize original_;
    QSize values_;
    bool locked_ = false;
    bool percent_ = false;
    double ratio_ = 1.0;
};

}  // namespace pixelpin::ui
