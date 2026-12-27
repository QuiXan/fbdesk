#include "lang.h"

#include <stddef.h>
#include <string.h>

struct LangPair {
    const char *en;
    const char *zh;
};

static const struct LangPair translations[] = {
    { "< back", "< 返回" },
    { "hide", "隐藏" },
    { "kb", "键盘" },
    { "term", "终端" },
    { "setting", "设置" },
    { "calib", "校准" },
    { "display", "显示" },
    { "system", "系统" },
    { "wifi", "无线网络" },
    { "lock screen", "锁屏" },
    { "double tap wake", "双击亮屏" },
    { "language", "语言" },
    { "diagnostics", "诊断信息" },
    { "brightness", "亮度" },
    { "screen off", "息屏" },
    { "bar height", "状态栏高度" },
    { "status margin", "状态栏边距" },
    { "accent", "强调色" },
    { "never", "从不" },
    { "n/a", "不可用" },
    { "blue", "蓝色" },
    { "green", "绿色" },
    { "violet", "紫色" },
    { "amber", "橙色" },
    { "custom", "自定义" },
    { "no backend", "无后端" },
    { "off", "已关闭" },
    { "not connected", "未连接" },
    { "connect to", "连接到" },
    { "password", "密码" },
    { "Enter = connect    back = cancel", "回车连接    返回取消" },
    { "no wifi backend", "无 WiFi 后端" },
    { "backend unavailable", "后端不可用" },
    { "wifi is off", "WiFi 已关闭" },
    { "scan failed", "扫描失败" },
    { "no networks found", "未发现网络" },
    { "%d networks", "%d 个网络" },
    { "scan", "扫描" },
    { "hidden", "隐藏" },
    { "hidden network", "隐藏网络" },
    { "SSID", "名称" },
    { "security", "安全" },
    { "connect", "连接" },
    { "wpa", "加密" },
    { "open", "开放" },
    { "Slide right to unlock", "向右滑动解锁" },
    { "power", "电源" },
    { "lock", "锁定" },
    { "reboot", "重启" },
    { "power off", "关机" },
    { "exit", "退出" },
    { "reboot?", "重启？" },
    { "power off?", "关机？" },
    { "cancel", "取消" },
    { "confirm", "确认" },
    { "no ip", "无 IP" },
    { "AC", "外接" },
    { "Charging", "充电中" },
    { "Discharging", "放电中" },
    { "Full", "已充满" },
    { "Unknown", "未知" },
    { "Not charging", "未充电" },
    { "display  %dx%d %dbpp  %.31s", "显示  %dx%d %dbpp  %.31s" },
    { "touch    %.63s  %.79s", "触摸    %.63s  %.79s" },
    { "touch    none", "触摸    无" },
    { "battery  %d%% %.23s", "电池  %d%% %.23s" },
    { "battery  present", "电池  已安装" },
    { "battery  not present", "电池  未安装" },
    { "backlight %.200s", "背光 %.200s" },
    { "backlight unavailable", "背光不可用" },
    { "network  %.15s %.15s", "网络  %.15s %.15s" },
    { "network  none", "网络  无" },
    { "Draw a large + on the touchscreen.", "在触摸屏上画一个大 + 号。" },
    { "1) horizontal stroke: left edge to right edge", "1) 横线：从屏幕左边到右边" },
    { "2) vertical stroke: top to the lowest touchable point", "2) 竖线：从顶部到可触摸最低点" },
    { "Dragging into the dead area is fine; the line just stops.", "拖到盲区也没关系，线会停在那里。" },
    { "Lift your finger between the two strokes.", "两条线之间请抬起手指。" },
    { "TOUCH CALIBRATION", "触摸校准" },
    { "Calibrated: %dx%d at (%d,%d)", "已校准：%dx%d，位置 (%d,%d)" },
    { "Reloading desktop...", "正在重新加载桌面..." },
    { "Horizontal: %s     Vertical: %s", "横线：%s     竖线：%s" },
    { "OK", "完成" },
    { "waiting", "等待" },
    { "touched area: %dx%d at (%d,%d)", "触摸区域：%dx%d，位置 (%d,%d)" },
};

const char *lang_zh_cn_tr(const char *en)
{
    size_t i;

    for (i = 0; i < sizeof(translations) / sizeof(translations[0]); i++) {
        if (strcmp(translations[i].en, en) == 0)
            return translations[i].zh;
    }
    return NULL;
}
