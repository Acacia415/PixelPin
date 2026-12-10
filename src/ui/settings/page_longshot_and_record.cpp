#include "ui/settings/settings_dialog_shell.hpp"

#include <QVBoxLayout>

namespace pixelpin::ui {

void SettingsDialogShell::buildPageLongshotAndRecord() {
    auto* page = addNavigationPage(QStringLiteral("长截图与录屏"));

    auto* lsCard = addSectionCard(page, QStringLiteral("滚动长截图拼接"));
    bindIntCombo(lsCard, "long_shot_init_action", QStringLiteral("进入长截图后默认动作"), data_.long_shot_init_action,
                 {{QStringLiteral("等待用户手动滚动 / 手动拍帧"), 0},
                  {QStringLiteral("自动注入平滑滚轮并实时拼接"), 1}});
    bindBool(lsCard, "long_shot_auto_crop", QStringLiteral("自动剔除顶部/底部固定导航栏与侧边滚动条"), data_.long_shot_auto_crop);
    bindBool(lsCard, "long_shot_respond_shortcuts", QStringLiteral("拼接过程中响应 Enter/Esc/Ctrl+Z 快捷键"), data_.long_shot_respond_shortcuts);

    auto* recCard = addSectionCard(page, QStringLiteral("原生区域录屏与音画混流"));
    bindStrCombo(recCard, "record_format", QStringLiteral("默认视频/动图编码格式"), data_.record_format,
                 {{QStringLiteral("MP4 (Media Foundation H.264 硬编)"), "mp4"},
                  {QStringLiteral("高画质自适应调色板 GIF"), "gif"},
                  {QStringLiteral("动图 WebP"), "webp"}});
    bindIntCombo(recCard, "record_fps", QStringLiteral("录制目标帧率 (FPS)"), data_.record_fps,
                 {{QStringLiteral("15 FPS"), 15},
                  {QStringLiteral("24 FPS"), 24},
                  {QStringLiteral("30 FPS"), 30},
                  {QStringLiteral("60 FPS"), 60}});
    bindIntCombo(recCard, "record_toolbar_display_mode", QStringLiteral("录屏控制栏显示策略"), data_.record_toolbar_display_mode,
                 {{QStringLiteral("录制期间隐藏控制栏"), 0},
                  {QStringLiteral("悬浮于录制区外侧"), 1},
                  {QStringLiteral("始终置顶常驻"), 2}});

    bindBool(recCard, "save_quick_recording_enabled", QStringLiteral("完成录制后直接按模板快速保存 (免弹窗)"), data_.save_quick_recording_enabled);
    bindString(recCard, "save_quick_recording_template", QStringLiteral("快速录屏输出路径模板"), data_.save_quick_recording_template);
    bindIntCombo(recCard, "save_quick_recording_conflict", QStringLiteral("录屏文件重名处理"), data_.save_quick_recording_conflict,
                 {{QStringLiteral("覆盖旧文件"), 0}, {QStringLiteral("自动追加递增序号"), 1}});

    bindBool(recCard, "record_show_key_mouse", QStringLiteral("叠加按键气泡提示与鼠标点击波纹"), data_.record_show_key_mouse);
    bindBool(recCard, "record_smooth_mouse_track", QStringLiteral("平滑鼠标移动轨迹采样"), data_.record_smooth_mouse_track);
    bindBool(recCard, "record_simplify_mouse_animation", QStringLiteral("简化低帧率 GIF 下的点击波纹动画"), data_.record_simplify_mouse_animation);
    bindBool(recCard, "record_exit_after_encode", QStringLiteral("编码落盘完成后自动退出录屏 HUD"), data_.record_exit_after_encode);

    bindInt(recCard, "record_keyboard_max_history", QStringLiteral("按键气泡同屏最大堆叠条数"), data_.record_keyboard_max_history, 1, 10);
    bindInt(recCard, "record_keyboard_keep_time", QStringLiteral("按键气泡停留秒数"), data_.record_keyboard_keep_time, 1, 10);
    bindInt(recCard, "record_keyboard_max_continue_char", QStringLiteral("单行连续字符最大拼接长度"), data_.record_keyboard_max_continue_char, 5, 60);

    page->addStretch(1);
}

}  // namespace pixelpin::ui
