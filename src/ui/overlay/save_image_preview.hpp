#pragma once

#include <QImage>
#include <QWidget>

namespace pixelpin::ui {

class SaveImagePreview final : public QWidget {
public:
    explicit SaveImagePreview(QWidget* parent);
    void setImage(const QImage& image, QSize exportSize = {});

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    QImage image_;
    QSize exportSize_;
};

}  // namespace pixelpin::ui
