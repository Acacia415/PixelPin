#pragma once

#include <QLineEdit>
#include <QStringList>

class QComboBox;
class QFrame;

namespace pixelpin::ui {

class SuffixLineEdit final : public QLineEdit {
    Q_OBJECT

public:
    explicit SuffixLineEdit(const QStringList& suffixes);

signals:
    void suffixSelected(const QString& suffix);

protected:
    void resizeEvent(QResizeEvent* event) override;

private:
    void syncSuffix();
    void updateSelectorGeometry();
    QComboBox* selector_;
    QFrame* separator_;
};

}  // namespace pixelpin::ui
