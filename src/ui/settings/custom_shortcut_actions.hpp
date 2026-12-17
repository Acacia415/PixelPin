#pragma once

#include <array>
#include <string_view>
#include <vector>

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

namespace swooframe::ui {

struct CustomCommand {
    const char* action;
    const char* variant;
    const char* label;
    const char* variantLabel;
};

inline constexpr std::array customCommands{
    CustomCommand{"screenshot", "", "截图", "打开截图工具栏"},
    CustomCommand{"screenshot", "copy", "截图", "直接复制"},
    CustomCommand{"screenshot", "polygon", "截图", "多边形截图"},
    CustomCommand{"delayScreenshot", "", "延时截图", "默认"},
    CustomCommand{"pin", "", "贴图", "默认"},
    CustomCommand{"restorePin", "", "恢复最近关闭的贴图", "默认"},
    CustomCommand{"pinWindows", "hideShow", "管理贴图窗口", "隐藏或显示全部"},
    CustomCommand{"pinWindows", "closeAll", "管理贴图窗口", "关闭全部"},
    CustomCommand{"pinWindows", "togglePenetration", "管理贴图窗口", "切换鼠标穿透"},
    CustomCommand{"translate", "", "截图翻译", "默认"},
    CustomCommand{"ocr", "", "文字识别", "默认"},
    CustomCommand{"longScreenshot", "", "长截图", "默认"},
    CustomCommand{"gif", "", "屏幕录制", "默认"},
    CustomCommand{"tableRecognition", "", "表格识别", "默认"},
    CustomCommand{"documentRecognition", "", "文档识别", "默认"},
    CustomCommand{"formulaRecognition", "", "公式识别", "默认"},
};

inline QJsonArray readCustomActions(std::string_view json) {
    const auto result = QJsonDocument::fromJson(QByteArray(json.data(), qsizetype(json.size()))).array();
    return result.size() <= 40 ? result : QJsonArray{};
}

inline QString customActionLabel(const QJsonObject& action) {
    const auto id = action.value("command").toString();
    const auto variant = action.value("variant").toString();
    for (const auto& spec : customCommands) {
        if (id == QLatin1StringView(spec.action) && variant == QLatin1StringView(spec.variant))
            return QString::fromUtf8(variant.isEmpty() ? spec.label : spec.variantLabel);
    }
    return id;
}

}  // namespace swooframe::ui
