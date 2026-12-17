#pragma once

#include <QImage>
#include <QWidget>

namespace swooframe::ui {

class SaveImagePreview final : public QWidget {
public:
    explicit SaveImagePreview(QWidget* parent);
    void setImage(const QImage& image);

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    QImage image_;
};

}  // namespace swooframe::ui
