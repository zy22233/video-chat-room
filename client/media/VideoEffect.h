#ifndef VIDEOEFFECT_H
#define VIDEOEFFECT_H

#include <QImage>
#include <QString>

/**
 * 视频特效（基于 OpenCV）
 *
 * 设计约束——这些约束来自实测，改动前请先看：
 *  1. 只处理教师端摄像头帧，**不处理屏幕共享**。屏幕共享的文字必须清晰可读，
 *     任何滤镜都会损伤文字边缘，会直接影响学生看板书。
 *  2. 输入输出都是 QImage::Format_RGB888 且**尺寸不变**。编码器按固定宽高初始化，
 *     改变尺寸会导致 sws 上下文与 YUV 缓冲不匹配。
 *  3. 全链路在 GUI 线程，单帧预算：15fps=66ms、25fps=40ms。实测耗时见 apply() 注释，
 *     超过预算的算法（卡通、美颜）内部走半分辨率路径。
 */
namespace VideoEffects {

enum Type {
    None = 0,       // 原图
    Grayscale,      // 灰度
    Binary,         // 黑白二值（文档/扫描件风格）
    Beauty,         // 美颜（保边平滑 + 与原图混合）
    Sharpen,        // 锐化
    EdgeDetect,     // 边缘检测
    Invert,         // 反色（可当"白板模式"：深色背景变亮）
    Emboss,         // 浮雕（灰色凸起感）
    Glitch,         // 故障艺术（RGB 错位 + 切片撕裂）
    Heatmap,        // 伪彩色 / 热成像
    Count
};

/** 下拉框显示名（与原 Type 顺序一一对应） */
const char *displayName(Type type);

/**
 * 就地对 QImage 应用特效。
 * @param image    必须是 Format_RGB888；非该格式时直接返回不做处理（避免调用方静默出错）
 * @param type     特效类型
 * @param strength 强度 0..100（效果与原图的混合比例），0 等价关闭，100 为满效果
 * @note 尺寸不变。若 OpenCV 处理失败，image 保持原样。
 * @note strength < 100 时会多一次整帧拷贝 + 一次 addWeighted，720p 约 +1.2ms。
 */
void apply(QImage &image, Type type, int strength = 100);

/**
 * 上一帧特效耗时（毫秒）。
 * 用于诊断："切到高清档后画面卡"到底是特效还是网络的问题，看这个数就知道。
 */
double lastCostMs();

} // namespace VideoEffects

#endif // VIDEOEFFECT_H

