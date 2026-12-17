#pragma once

#include <memory>

#include <QImage>
#include <QString>

#include "swooframe/contracts/geometry.hpp"

namespace swooframe::ui {

enum class PinSourceState { Active, Minimized, Closed };

class PinNativeWindowSource final {
public:
    static std::unique_ptr<PinNativeWindowSource> detect(const contracts::PixelRect& selection);
    ~PinNativeWindowSource();

    [[nodiscard]] contracts::PixelRect screenSelection() const noexcept;
    [[nodiscard]] QString title() const;
    [[nodiscard]] PinSourceState state() const noexcept;
    [[nodiscard]] QImage capture() const;
    bool synchronize(quintptr destination, const QRect& contentPixels, bool visible);
    bool hideOriginal();
    void stop();

private:
    struct Native;
    explicit PinNativeWindowSource(std::unique_ptr<Native> native);
    std::unique_ptr<Native> native_;
};

}  // namespace swooframe::ui
