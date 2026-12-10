#pragma once

#include <QString>

#include <vector>

namespace pixelpin::core::toolbox {

enum class MathKind { Row, Identifier, Number, Operator, Text, Fraction, Root, IndexedRoot, Script };

struct MathNode {
    MathKind kind = MathKind::Row;
    QString text;
    std::vector<MathNode> children;
};

QString formulaSvg(const MathNode& node);

}  // namespace pixelpin::core::toolbox
