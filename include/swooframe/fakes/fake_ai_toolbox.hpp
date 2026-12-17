#pragma once

#include <filesystem>
#include <fstream>
#include <stop_token>

#include "swooframe/contracts/i_ai_toolbox_and_system.hpp"

namespace swooframe::fakes {

class FakeAiToolboxService final : public contracts::IAiToolboxService {
public:
    [[nodiscard]] contracts::TableRecognitionResult recognizeTable(
        const contracts::ImageBuffer& img, std::stop_token st = {}) override {
        if (st.stop_requested() || img.empty()) {
            return {false, "Empty or cancelled", 0, 0, {}, {}};
        }
        contracts::TableRecognitionResult out;
        out.ok = true;
        out.rows = 2;
        out.cols = 2;
        out.cells = {
            {0, 0, 1, 1, "Item"},
            {0, 1, 1, 1, "Value"},
            {1, 0, 1, 1, "Swooframe"},
            {1, 1, 1, 1, "C++20"}};
        out.markdownPreview = "| Item | Value |\n| --- | --- |\n| Swooframe | C++20 |";
        return out;
    }

    [[nodiscard]] contracts::DocumentRecognitionResult recognizeDocument(
        const contracts::ImageBuffer& img, std::stop_token st = {}) override {
        if (st.stop_requested() || img.empty()) {
            return {false, "Empty or cancelled", {}, {}};
        }
        return {true, {}, "# Swooframe Document\n\nRecognized paragraph.", "\\section{Swooframe Document}"};
    }

    [[nodiscard]] contracts::FormulaRecognitionResult recognizeFormula(
        const contracts::ImageBuffer& img, std::stop_token st = {}) override {
        if (st.stop_requested() || img.empty()) {
            return {false, "Empty or cancelled", {}, {}, {}};
        }
        return {
            true,
            {},
            "E = mc^2",
            "<math><mi>E</mi><mo>=</mo><mi>m</mi><msup><mi>c</mi><mn>2</mn></msup></math>",
            "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"80\" height=\"24\"><text y=\"18\">E=mc^2</text></svg>"};
    }

    bool exportTableXlsx(
        const contracts::TableRecognitionResult& table,
        const std::filesystem::path& outPath) const override {
        if (!table.ok || outPath.empty()) {
            return false;
        }
        std::filesystem::create_directories(outPath.parent_path());
        std::ofstream ofs(outPath, std::ios::binary);
        if (!ofs) {
            return false;
        }
        ofs << "PK\x03\x04" "FAKE_XLSX:" << table.markdownPreview;
        return true;
    }

    bool exportDocument(
        const contracts::DocumentRecognitionResult& doc,
        contracts::DocumentExportFormat,
        const std::filesystem::path& outPath) const override {
        if (!doc.ok || outPath.empty()) {
            return false;
        }
        std::filesystem::create_directories(outPath.parent_path());
        std::ofstream ofs(outPath, std::ios::binary);
        if (!ofs) {
            return false;
        }
        ofs << doc.markdown;
        return true;
    }
};

}  // namespace swooframe::fakes
