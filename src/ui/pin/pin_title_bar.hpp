#pragma once

#include <QLineEdit>

namespace swooframe::ui {

class PinWindow;

class PinTitleBar final : public QLineEdit {
    Q_OBJECT

public:
    explicit PinTitleBar(PinWindow& pin);
    void displayTitle(const QString& title);
    void beginEdit();
    void sync();

protected:
    void keyPressEvent(QKeyEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void focusOutEvent(QFocusEvent* event) override;

private:
    void commit();
    void setEditing(bool editing);

    PinWindow& pin_;
    QString previousTitle_;
};

}  // namespace swooframe::ui
