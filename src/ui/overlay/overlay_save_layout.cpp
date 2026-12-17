#include "ui/overlay/overlay_save_dialog.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QCursor>
#include <QFormLayout>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QScreen>
#include <QScrollArea>
#include <QSettings>
#include <QShortcut>
#include <QSignalBlocker>
#include <QSlider>
#include <QSpinBox>
#include <QStackedWidget>
#include <QTimer>
#include <QVBoxLayout>
#include <QWindow>

#include "ui/foundation/native_save_dialog.hpp"
#include "ui/foundation/theme_manager.hpp"
#include "ui/overlay/save_image_preview.hpp"

namespace swooframe::ui {

void OverlaySaveDialog::buildEditor(const QString& directory, const QString& name, const QString& format) {
    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(20, 16, 20, 16);
    views_ = new QStackedWidget(this);
    outer->addWidget(views_);
    auto* editor = new QWidget(views_);
    views_->addWidget(editor);
    auto* root = new QVBoxLayout(editor);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(12);
    auto* title = new QLabel(QStringLiteral("导出图像"), this);
    title->setStyleSheet(QStringLiteral("font-size:21px;font-weight:600;"));
    root->addWidget(title);

    auto* body = new QHBoxLayout;
    body->setSpacing(14);
    auto* previewCard = new GlassCard(this, glassEffect(), resolveEffectiveDarkMode(settings_.theme_mode));
    auto* previewColumn = new QVBoxLayout(previewCard);
    auto* previewHeader = new QHBoxLayout;
    previewHeader->addWidget(new QLabel(QStringLiteral("图像预览"), previewCard));
    previewHeader->addStretch();
    previewMode_ = new QComboBox(previewCard);
    previewMode_->setObjectName(QStringLiteral("savePreviewMode"));
    previewMode_->addItems({QStringLiteral("原图"), QStringLiteral("导出预览 · F6")});
    previewHeader->addWidget(previewMode_);
    previewPage_ = new QSpinBox(previewCard);
    previewPage_->setObjectName(QStringLiteral("savePdfPreviewPage"));
    previewPage_->setRange(1, 1);
    previewPage_->setPrefix(QStringLiteral("第 "));
    previewPage_->setSuffix(QStringLiteral(" 页"));
    previewPage_->hide();
    previewHeader->addWidget(previewPage_);
    previewColumn->addLayout(previewHeader);
    preview_ = new SaveImagePreview(previewCard);
    previewColumn->addWidget(preview_, 1);
    previewCaption_ = new QLabel(previewCard);
    previewCaption_->setObjectName(QStringLiteral("savePreviewCaption"));
    previewColumn->addWidget(previewCaption_);
    body->addWidget(previewCard, 3);

    auto* scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setMinimumWidth(330);
    auto* formHost = new GlassCard(scroll, glassEffect(), resolveEffectiveDarkMode(settings_.theme_mode));
    editorForm_ = formHost;
    auto* form = new QVBoxLayout(formHost);
    form->setSpacing(10);
    form->addWidget(new QLabel(QStringLiteral("保存位置"), formHost));
    directoryEdit_ = new QLineEdit(directory, formHost);
    directoryEdit_->setCursorPosition(0);
    directoryEdit_->setAccessibleName(QStringLiteral("保存目录"));
    auto* directoryRow = new QHBoxLayout;
    directoryRow->addWidget(directoryEdit_, 1);
    if (hasNativeSaveDialog()) {
        auto* browse = new QPushButton(QStringLiteral("浏览…"), formHost);
        browse->setAutoDefault(false);
        connect(browse, &QPushButton::clicked, this, &OverlaySaveDialog::browseSaveDirectory);
        directoryRow->addWidget(browse);
    }
    if (preferences_) {
        auto* tags = new QPushButton(QStringLiteral("标签"), formHost);
        tags->setObjectName(QStringLiteral("saveDirectoryTags"));
        tags->setAutoDefault(false);
        connect(tags, &QPushButton::clicked, this, &OverlaySaveDialog::showDirectoryTags);
        directoryRow->addWidget(tags);
    }
    form->addLayout(directoryRow);

    form->addWidget(new QLabel(QStringLiteral("文件名和格式"), formHost));
    auto* filenameRow = new QHBoxLayout;
    filenameEdit_ = new QLineEdit(name, formHost);
    filenameEdit_->setAccessibleName(QStringLiteral("文件名"));
    filenameRow->addWidget(filenameEdit_, 1);
    formatCombo_ = new QComboBox(formHost);
    formatCombo_->setAccessibleName(QStringLiteral("图像格式"));
    for (const QString& ext : {QStringLiteral("webp"), QStringLiteral("png"), QStringLiteral("tiff"),
                               QStringLiteral("jpg"), QStringLiteral("bmp"), QStringLiteral("avif"), QStringLiteral("pdf")})
        formatCombo_->addItem(ext.toUpper(), ext);
    formatCombo_->setCurrentIndex(formatCombo_->findData(format));
    filenameRow->addWidget(formatCombo_);
    form->addLayout(filenameRow);
    pathStatus_ = new QLabel(formHost);
    pathStatus_->setObjectName(QStringLiteral("savePathStatus"));
    pathStatus_->setWordWrap(true);
    form->addWidget(pathStatus_);

    resizeControls_ = new QWidget(formHost);
    auto* sizeForm = new QFormLayout(resizeControls_);
    sizeForm->setContentsMargins(0, 0, 0, 0);
    unitCombo_ = new QComboBox(formHost);
    unitCombo_->setObjectName(QStringLiteral("saveSizeUnit"));
    unitCombo_->addItems({QStringLiteral("像素"), QStringLiteral("百分比")});
    sizeForm->addRow(QStringLiteral("调整尺寸"), unitCombo_);
    auto* dimensions = new QHBoxLayout;
    widthInput_ = new QSpinBox(formHost);
    widthInput_->setObjectName(QStringLiteral("saveWidth"));
    widthInput_->setAccessibleName(QStringLiteral("宽度"));
    heightInput_ = new QSpinBox(formHost);
    heightInput_->setObjectName(QStringLiteral("saveHeight"));
    heightInput_->setAccessibleName(QStringLiteral("高度"));
    dimensions->addWidget(widthInput_);
    dimensions->addWidget(new QLabel(QStringLiteral("×"), formHost));
    dimensions->addWidget(heightInput_);
    sizeForm->addRow(dimensions);
    auto* resizeActions = new QHBoxLayout;
    auto* lock = new QCheckBox(QStringLiteral("锁定比例"), formHost);
    lock->setObjectName(QStringLiteral("saveLockAspect"));
    lock->setChecked(preferences_ && preferences_->value(QStringLiteral("lock_aspect"), false).toBool());
    imageSize_.setLocked(lock->isChecked());
    resetSize_ = new QPushButton(QStringLiteral("恢复原尺寸"), formHost);
    resetSize_->setObjectName(QStringLiteral("saveResetSize"));
    resetSize_->setAutoDefault(false);
    resizeActions->addWidget(lock);
    resizeActions->addWidget(resetSize_);
    sizeForm->addRow(resizeActions);
    form->addWidget(resizeControls_);

    qualityControls_ = new QWidget(formHost);
    auto* qualityRow = new QHBoxLayout(qualityControls_);
    qualityRow->setContentsMargins(0, 0, 0, 0);
    qualityRow->addWidget(new QLabel(QStringLiteral("质量"), formHost));
    qualitySlider_ = new QSlider(Qt::Horizontal, formHost);
    qualitySlider_->setAccessibleName(QStringLiteral("质量"));
    qualitySlider_->setRange(0, 100);
    qualitySlider_->setValue(settings_.save_quality);
    qualityRow->addWidget(qualitySlider_, 1);
    qualityValueLabel_ = new QLabel(formHost);
    qualityRow->addWidget(qualityValueLabel_);
    form->addWidget(qualityControls_);
    formatNote_ = new QLabel(formHost);
    formatNote_->setWordWrap(true);
    form->addWidget(formatNote_);

    pdfControls_ = new QWidget(formHost);
    paperForm_ = new QFormLayout(pdfControls_);
    paperForm_->setContentsMargins(0, 0, 0, 0);
    paperCombo_ = new QComboBox(pdfControls_);
    paperCombo_->setObjectName(QStringLiteral("savePdfPaper"));
    paperCombo_->addItems({QStringLiteral("A4"), QStringLiteral("A3"), QStringLiteral("原始尺寸")});
    orientationCombo_ = new QComboBox(pdfControls_);
    orientationCombo_->setObjectName(QStringLiteral("savePdfOrientation"));
    orientationCombo_->addItems({QStringLiteral("纵向"), QStringLiteral("横向")});
    marginCombo_ = new QComboBox(pdfControls_);
    marginCombo_->setObjectName(QStringLiteral("savePdfMargins"));
    marginCombo_->addItems({QStringLiteral("普通"), QStringLiteral("无"), QStringLiteral("窄"),
                           QStringLiteral("适中"), QStringLiteral("宽")});
    paginationCombo_ = new QComboBox(pdfControls_);
    paginationCombo_->setObjectName(QStringLiteral("savePdfPagination"));
    paginationCombo_->addItems({QStringLiteral("单页"), QStringLiteral("多页")});
    paperForm_->addRow(QStringLiteral("纸张"), paperCombo_);
    paperForm_->addRow(QStringLiteral("方向"), orientationCombo_);
    paperForm_->addRow(QStringLiteral("页边距"), marginCombo_);
    paperForm_->addRow(QStringLiteral("分页"), paginationCombo_);
    form->addWidget(pdfControls_);
    form->addStretch();
    scroll->setWidget(formHost);
    body->addWidget(scroll, 2);
    root->addLayout(body, 1);

    auto* footer = new QHBoxLayout;
    statusLabel_ = new QLabel(this);
    statusLabel_->setWordWrap(true);
    footer->addWidget(statusLabel_, 1);
    if (hasNativeSaveDialog()) {
        systemButton_ = new QPushButton(QStringLiteral("系统保存窗口…"), this);
        systemButton_->setAutoDefault(false);
        connect(systemButton_, &QPushButton::clicked, this, [this]() { useNativeSaveDialog(false); });
        footer->addWidget(systemButton_);
    }
    saveButton_ = new QPushButton(QStringLiteral("保存"), this);
    saveButton_->setObjectName(QStringLiteral("primary"));
    saveButton_->setDefault(true);
    footer->addWidget(saveButton_);
    root->addLayout(footer);

    connect(saveButton_, &QPushButton::clicked, this, [this]() { saveToTargetPath(); });
    const auto pathChanged = [this]() { refreshPathStatus(); updateSaveActions(); };
    connect(directoryEdit_, &QLineEdit::textChanged, this, pathChanged);
    connect(filenameEdit_, &QLineEdit::textChanged, this, pathChanged);
    connect(formatCombo_, &QComboBox::currentIndexChanged, this, &OverlaySaveDialog::syncFormatControls);
    connect(previewMode_, &QComboBox::currentIndexChanged, this, &OverlaySaveDialog::refreshPreview);
    connect(paperCombo_, &QComboBox::currentIndexChanged, this, &OverlaySaveDialog::syncPaperControls);
    connect(orientationCombo_, &QComboBox::currentIndexChanged, this, &OverlaySaveDialog::refreshPreview);
    connect(marginCombo_, &QComboBox::currentIndexChanged, this, &OverlaySaveDialog::refreshPreview);
    connect(paginationCombo_, &QComboBox::currentIndexChanged, this, &OverlaySaveDialog::refreshPreview);
    connect(previewPage_, &QSpinBox::valueChanged, this, &OverlaySaveDialog::refreshPreview);
    connect(unitCombo_, &QComboBox::currentIndexChanged, this, [this](int index) {
        imageSize_.setPercent(index == 1);
        syncResizeControls();
    });
    connect(widthInput_, &QSpinBox::valueChanged, this, [this](int value) {
        imageSize_.setWidth(value);
        syncResizeControls();
    });
    connect(heightInput_, &QSpinBox::valueChanged, this, [this](int value) {
        imageSize_.setHeight(value);
        syncResizeControls();
    });
    connect(lock, &QCheckBox::toggled, this, [this](bool locked) {
        imageSize_.setLocked(locked);
        if (preferences_) preferences_->setValue(QStringLiteral("lock_aspect"), locked);
    });
    connect(resetSize_, &QPushButton::clicked, this, [this]() {
        imageSize_.reset();
        syncResizeControls();
    });
    connect(new QShortcut(QKeySequence(Qt::Key_F6), this), &QShortcut::activated, this,
            [this]() { if (!pdfMode_) previewMode_->setCurrentIndex(1 - previewMode_->currentIndex()); });
    connect(new QShortcut(QKeySequence(QStringLiteral("Ctrl+W")), this), &QShortcut::activated,
            this, &QDialog::reject);

    auto* qualityCommit = new QTimer(this);
    qualityCommit->setSingleShot(true);
    qualityCommit->setInterval(160);
    const auto commitQuality = [this]() {
        if (!settingsStore_) return;
        auto current = settingsStore_->current();
        if (current.save_quality == selectedQuality()) return;
        current.save_quality = selectedQuality();
        (void)settingsStore_->save(current);
    };
    connect(qualityCommit, &QTimer::timeout, this, commitQuality);
    connect(this, &QDialog::finished, this, [qualityCommit, commitQuality]() {
        if (qualityCommit->isActive()) {
            qualityCommit->stop();
            commitQuality();
        }
    });
    connect(qualitySlider_, &QSlider::valueChanged, this, [this, qualityCommit]() {
        syncFormatControls();
        qualityCommit->start();
    });
}

void OverlaySaveDialog::showModernDialog() {
    classicWrite_ = false;
    previewEnabled_ = true;
    refreshPreview();
    auto* screen = QGuiApplication::screenAt(QCursor::pos());
    if (!screen) screen = QGuiApplication::primaryScreen();
    if (screen) {
        setScreen(screen);
        winId();
        const QRect available = screen->availableGeometry();
        const QSize size = QSize(1200, 800).boundedTo(available.size());
        const QRect frame(available.topLeft() + QPoint((available.width() - size.width()) / 2,
                                                      (available.height() - size.height()) / 2), size);
        resize(frame.marginsRemoved(windowHandle()->frameMargins()).size());
        move(frame.topLeft());
    }
    open();
}

bool OverlaySaveDialog::validExportSize() const {
    const QSize output = exportSize();
    const auto sourcePixels = static_cast<int64_t>(previewImage_.width()) * previewImage_.height();
    return !previewImage_.isNull() && output.width() <= 99999 && output.height() <= 99999 &&
           static_cast<int64_t>(output.width()) * output.height() <= std::max(sourcePixels, settings_.max_capture_pixels);
}

void OverlaySaveDialog::syncResizeControls() {
    const QSize size = imageSize_.values();
    const QString suffix = imageSize_.percent() ? QStringLiteral("%") : QString{};
    const QSignalBlocker widthBlock(widthInput_);
    const QSignalBlocker heightBlock(heightInput_);
    widthInput_->setRange(1, imageSize_.maximum());
    heightInput_->setRange(1, imageSize_.maximum());
    widthInput_->setSuffix(suffix);
    heightInput_->setSuffix(suffix);
    widthInput_->setValue(size.width());
    heightInput_->setValue(size.height());
    resetSize_->setEnabled(exportSize() != previewImage_.size());
    refreshPreview();
}

SavePdfOptions OverlaySaveDialog::currentPdfOptions() const {
    return {
        static_cast<SavePdfPaper>(paperCombo_->currentIndex()),
        orientationCombo_->currentIndex() == 1 ? QPageLayout::Landscape : QPageLayout::Portrait,
        static_cast<SavePdfMargins>(marginCombo_->currentIndex()),
        paginationCombo_->currentIndex() == 1
    };
}

void OverlaySaveDialog::syncPaperControls() {
    const bool original = paperCombo_->currentIndex() == static_cast<int>(SavePdfPaper::Original);
    if (original) {
        const QSignalBlocker blockOrientation(orientationCombo_);
        const QSignalBlocker blockMargin(marginCombo_);
        const QSignalBlocker blockPagination(paginationCombo_);
        orientationCombo_->setCurrentIndex(0);
        marginCombo_->setCurrentIndex(static_cast<int>(SavePdfMargins::None));
        paginationCombo_->setCurrentIndex(0);
    }
    orientationCombo_->setEnabled(!original);
    marginCombo_->setEnabled(!original);
    refreshPreview();
}

void OverlaySaveDialog::refreshPreview() {
    updateExportRequest();
    updateSaveActions();
    if (pdfMode_) {
        const auto& plan = preparedExport_.pdf;
        const QSignalBlocker blockPage(previewPage_);
        const int pageCount = plan ? plan->pageCount : 0;
        previewPage_->setRange(1, std::max(1, pageCount));
        previewPage_->setVisible(pageCount > 1);
        paperForm_->setRowVisible(paginationCombo_, plan && plan->canPaginate);
        QImage page;
        if (plan) {
            page = previewPage_->value() == 1 ? preparedExport_.preview
                : renderSavePdfPreview(previewImage_, *plan, previewPage_->value() - 1);
        }
        preview_->setImage(page);
        previewCaption_->setText(plan ? QStringLiteral("PDF · %1 页").arg(pageCount) : QStringLiteral("PDF 页面预览"));
        return;
    }
    previewPage_->hide();
    const bool showExport = previewMode_->currentIndex() == 1;
    const QSize shown = showExport ? exportSize() : previewImage_.size();
    preview_->setImage(showExport ? preparedExport_.preview : previewImage_);
    previewCaption_->setText(showExport && preparedExport_.preview.isNull() ? QStringLiteral("暂无导出预览") :
        QStringLiteral("%1 · %2 × %3").arg(showExport ? QStringLiteral("导出") : QStringLiteral("原图"))
                                      .arg(shown.width()).arg(shown.height()));
}

}  // namespace swooframe::ui
