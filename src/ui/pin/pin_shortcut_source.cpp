#include "ui/pin/pin_window.hpp"

#include <algorithm>
#include <QApplication>
#include <QClipboard>
#include <QImageReader>
#include <QMimeData>
#include <QMovie>
#include <QPainter>
#include <QTextDocument>

namespace swooframe::ui {
namespace {
class ClipboardDocument final : public QTextDocument {
    // Pasted HTML must not load external resources from the machine or network.
    QVariant loadResource(int, const QUrl&) override { return QImage{}; }
};
}  // namespace

void PinWindow::setShortcutSource(PinShortcutSource source) {
    delete movie_;
    movie_ = nullptr;
    formatted_ = false;
    shortcutSource_ = std::move(source);
    if (!shortcutSource_.text.isEmpty()) {
        setOcrResult(shortcutSource_.textLayout);
        return;
    }
    const auto& path = shortcutSource_.animationPath;
    if (path.isEmpty()) return;
    QImageReader reader(path);
    if (!reader.supportsAnimation() || reader.imageCount() < 2) return;
    movie_ = new QMovie(path, reader.format(), this);
    connect(movie_, &QMovie::frameChanged, this, [this] {
        if (movie_) updateLiveFrame(movie_->currentImage());
    });
    movie_->start();
    movie_->setPaused(true);
}

bool PinWindow::handleSourceShortcut(std::string_view id) {
    if (movie_ && id.starts_with("animation.")) {
        if (id == "animation.pause") {
            if (movie_->state() != QMovie::Running && movie_->currentFrameNumber() == movie_->frameCount() - 1)
                movie_->jumpToFrame(0);
            if (movie_->state() == QMovie::NotRunning) movie_->start();
            else movie_->setPaused(movie_->state() == QMovie::Running);
        } else if (id == "animation.next" || id == "animation.prev") {
            if (movie_->state() == QMovie::Running) movie_->setPaused(true);
            const int frames = movie_->frameCount();
            if (frames > 0) movie_->jumpToFrame((movie_->currentFrameNumber() + frames + (id == "animation.next" ? 1 : -1)) % frames);
        } else if (id == "animation.reset") movie_->setSpeed(100);
        else movie_->setSpeed(std::clamp(movie_->speed() + (id == "animation.faster" ? 25 : -25), 25, 400));
        return true;
    }
    if (id == "pin.plain_text" || id == "pin.html_text") {
        if (shortcutSource_.text.isEmpty()) return true;
        if (id == "pin.plain_text") QApplication::clipboard()->setText(shortcutSource_.text);
        else if (!shortcutSource_.html.isEmpty()) {
            auto* mime = new QMimeData;
            mime->setHtml(shortcutSource_.html);
            mime->setText(shortcutSource_.text);
            QApplication::clipboard()->setMimeData(mime);
        }
        return true;
    }
    if (shortcutSource_.text.isEmpty()) return false;
    if (id == "text.selection") setTextSelectable(!isTextSelectable());
    else if (id == "text.select_all") {
        setTextSelectable(true);
        ocrLayer_.selectAll();
        update();
    } else if (id == "pin.text_plain") {
        if (shortcutSource_.html.isEmpty()) return true;
        formatted_ = !formatted_;
        if (!formatted_) {
            setDisplayImage({});
            setOcrResult(shortcutSource_.textLayout);
            return true;
        }
        ClipboardDocument doc;
        doc.setHtml(shortcutSource_.html);
        doc.setTextWidth(std::max(1, baseImage_.width() - 28));
        QImage image(baseImage_.size(), QImage::Format_ARGB32_Premultiplied);
        image.fill(Qt::white);
        QPainter painter(&image);
        painter.translate(14, 10);
        doc.drawContents(&painter);
        painter.end();
        setDisplayImage(image);
    } else return false;
    return true;
}

}  // namespace swooframe::ui
