#pragma once

#include <memory>
#include <stop_token>

#include <QImage>
#include <QTimer>

#include "swooframe/contracts/i_translator_service.hpp"
#include "swooframe/contracts/settings_data.hpp"
#include "ui/foundation/dwm_glass_helper.hpp"

class QAbstractButton;
class QComboBox;
class QLabel;
class QProgressBar;
class QStackedWidget;
class QTextBrowser;

namespace swooframe::ui {

class TranslationWorker;

class TranslationWindow final : public GlassDialog {
    Q_OBJECT

public:
    TranslationWindow(contracts::ImageBuffer source, const contracts::SettingsData& settings,
                      TranslationWorker& worker, QWidget* parent = nullptr);
    ~TranslationWindow() override;
    void applySettings(const contracts::SettingsData& settings);
    void startTranslation();
    void reject() override;

signals:
    void pinRequested(const QImage& image);
    void settingsRequested();

protected:
    void closeEvent(QCloseEvent* event) override;

private:
    void cancelTranslation();
    void setBusy(bool busy);
    void showImage(const QImage& image);
    void renderResult();
    void receiveBlock(const contracts::TranslatedBlock& block);

    TranslationWorker& worker_;
    const contracts::ImageBuffer source_;
    QImage sourceImage_;
    contracts::SettingsData settings_;
    std::shared_ptr<std::stop_source> request_;
    contracts::TranslationOutcome outcome_;
    QTimer previewTimer_;
    QComboBox *engine_ = nullptr, *target_ = nullptr, *mode_ = nullptr;
    QLabel *status_ = nullptr, *preview_ = nullptr;
    QProgressBar* progress_ = nullptr;
    QStackedWidget* views_ = nullptr;
    QTextBrowser* bilingual_ = nullptr;
    QAbstractButton *retry_ = nullptr, *copy_ = nullptr, *pin_ = nullptr;
    bool completed_ = false;
};

}  // namespace swooframe::ui
