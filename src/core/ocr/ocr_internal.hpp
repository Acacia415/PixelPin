#pragma once

#include <filesystem>
#include <memory>
#include <span>

#include <QImage>
#include <QPointF>

#include "swooframe/contracts/i_ocr_engine.hpp"

namespace swooframe::core::ocr {

using namespace contracts;
using Quad = std::array<QPointF, 4>;

struct FloatTensor {
    std::vector<int64_t> shape;
    std::vector<float> values;
};

enum class Model { Detection, Recognition, Orientation };

class Models {
public:
    explicit Models(const std::filesystem::path& recognitionWeights = {});
    ~Models();
    std::vector<OcrLine> linesFor(const ImageBuffer& image, std::stop_token stop) const;
    FloatTensor run(Model model, std::span<float> input, int height, int width, std::stop_token stop) const;
    const std::vector<std::string>& symbols() const;

private:
    struct State;
    std::unique_ptr<State> state_;
};

std::vector<Quad> textRegions(std::span<const float> probabilities, int width, int height,
                              QSize original, std::stop_token stop);

std::vector<OcrLine> recognizeLines(const ImageBuffer& image, const Models& models, std::stop_token stop);
void assembleText(OcrResult& result, const OcrOptions& options);
std::vector<QrCodeHit> findQrCodes(const ImageBuffer& image, std::stop_token stop);
PixelRect boundsFor(const std::array<PixelPoint, 4>& points, int width, int height);

}  // namespace swooframe::core::ocr
