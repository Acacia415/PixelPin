#pragma once

#include <QLineEdit>
#include <QStringList>

class QComboBox;

namespace swooframe::ui {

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
    QWidget* separator_;
};

}  // namespace swooframe::ui
