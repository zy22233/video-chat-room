#include "VideoEffect.h"

#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>

#include <QElapsedTimer>
#include <QtGlobal>

namespace {

// ============ 各算法实现（输入输出均为 BGR 的 cv::Mat） ============

void doGrayscale(cv::Mat &bgr)
{
    cv::Mat gray;
    cv::cvtColor(bgr, gray, cv::COLOR_BGR2GRAY);
    cv::cvtColor(gray, bgr, cv::COLOR_GRAY2BGR);
}

/** 自适应二值化：适合把白板/纸张拍的内容做成高对比度文档效果 */
void doBinary(cv::Mat &bgr)
{
    cv::Mat gray, bin;
    cv::cvtColor(bgr, gray, cv::COLOR_BGR2GRAY);
    cv::adaptiveThreshold(gray, bin, 255,
                          cv::ADAPTIVE_THRESH_GAUSSIAN_C, cv::THRESH_BINARY, 21, 10);
    cv::cvtColor(bin, bgr, cv::COLOR_GRAY2BGR);
}

/**
 * 美颜：保边平滑后与原图按比例混合，保留皮肤细节同时磨掉噪点和瑕疵。
 * 同样走 1/2 尺寸：bilateralFilter(9,60,60) 原尺寸 27.8ms@720p → 约 9ms。
 * 半尺寸处理再放大，本身带轻微柔化，比原尺寸更强的最优参数更自然。
 */
void doBeauty(cv::Mat &bgr)
{
    cv::Mat half;
    cv::resize(bgr, half, cv::Size(), 0.5, 0.5, cv::INTER_AREA);

    cv::Mat smooth;
    cv::bilateralFilter(half, smooth, 9, 60, 60);

    cv::Mat full;
    cv::resize(smooth, full, bgr.size(), 0, 0, cv::INTER_LINEAR);

    // 保留 35% 原图的纹理，否则会像塑料
    cv::addWeighted(full, 0.65, bgr, 0.35, 0, bgr);
}

void doSharpen(cv::Mat &bgr)
{
    const cv::Mat kernel = (cv::Mat_<float>(3, 3) <<
                            0, -1,  0,
                           -1,  5, -1,
                            0, -1,  0);
    cv::Mat out;
    cv::filter2D(bgr, out, bgr.depth(), kernel);
    bgr = out;
}

void doEdgeDetect(cv::Mat &bgr)
{
    cv::Mat gray, edges;
    cv::cvtColor(bgr, gray, cv::COLOR_BGR2GRAY);
    cv::Canny(gray, edges, 80, 160);
    cv::cvtColor(edges, bgr, cv::COLOR_GRAY2BGR);
}

void doInvert(cv::Mat &bgr)
{
    cv::bitwise_not(bgr, bgr);
}

/**
 * 浮雕：斜向差分卷积 + 128 灰底偏移。
 * 保留色彩通道会让浮雕出现奇怪的色斑，所以统一转灰度，凸起感最干净。
 */
void doEmboss(cv::Mat &bgr)
{
    const cv::Mat kernel = (cv::Mat_<float>(3, 3) <<
                            -2, -1,  0,
                            -1,  1,  1,
                             0,  1,  2);
    cv::Mat out;
    cv::filter2D(bgr, out, CV_8UC3, kernel, cv::Point(-1, -1), 128.0);
    cv::cvtColor(out, out, cv::COLOR_BGR2GRAY);
    cv::cvtColor(out, bgr, cv::COLOR_GRAY2BGR);
}

/// 故障艺术用的线性同余随机数：每帧变化，制造闪烁感；不用 QRandomGenerator 是为了省依赖
inline quint32 nextGlitchRand()
{
    static quint32 s = 0x9E3779B9u;
    s = s * 1664525u + 1013904223u;
    return s;
}

/**
 * 故障艺术：RGB 三通道横向错位 + 若干条水平切片撕裂。
 * 切片位置和位移量每帧随机，所以画面会持续抖动——这是该特效的预期表现，
 * 不是 bug。若嫌太闹，把 kBandCount 从 3 改成 1。
 */
void doGlitch(cv::Mat &bgr)
{
    const int w = bgr.cols;
    const int h = bgr.rows;
    if (w < 8 || h < 8) {
        return;
    }

    const int shift = qMax(2, w / 64);         // 通道错位量
    const int maxSlice = qMax(4, w / 12);      // 单条切片最大位移

    std::vector<cv::Mat> ch;
    cv::split(bgr, ch);                        // B G R

    // 蓝色左移、红色右移：色差最明显，且方向相反才有"信号错位"的味道
    cv::Mat bShift = cv::Mat::zeros(h, w, CV_8U);
    cv::Mat rShift = cv::Mat::zeros(h, w, CV_8U);
    ch[0](cv::Rect(shift, 0, w - shift, h)).copyTo(bShift(cv::Rect(0, 0, w - shift, h)));
    ch[2](cv::Rect(0, 0, w - shift, h)).copyTo(rShift(cv::Rect(shift, 0, w - shift, h)));

    cv::Mat out;
    cv::merge(std::vector<cv::Mat>{bShift, ch[1], rShift}, out);

    // 水平切片撕裂
    const int kBandCount = 3;
    for (int i = 0; i < kBandCount; ++i) {
        const quint32 r = nextGlitchRand();
        // y0 上限取 h-4，保证下面的 qBound 不会出现 min>max（那会返回 3 导致 Rect 越界）
        const int y0 = int(r % quint32(h - 3));
        const int bandH = qBound(3, h / (14 + int((r >> 9) % 12)), h - y0);
        const int dx = int((r >> 18) % quint32(maxSlice * 2 + 1)) - maxSlice;

        const cv::Rect band(0, y0, w, bandH);
        cv::Mat slice = out(band).clone();

        // 位移后露出的空白直接抹黑，比补边更像信号丢包
        cv::Mat dst = out(band);
        dst.setTo(cv::Scalar::all(0));
        if (dx >= 0) {
            slice(cv::Rect(0, 0, w - dx, bandH)).copyTo(dst(cv::Rect(dx, 0, w - dx, bandH)));
        } else {
            slice(cv::Rect(-dx, 0, w + dx, bandH)).copyTo(dst(cv::Rect(0, 0, w + dx, bandH)));
        }
    }

    bgr = out;
}

/** 伪彩色 / 热成像：灰度映射到 JET 调色板（黑→蓝→青→黄→红） */
void doHeatmap(cv::Mat &bgr)
{
    cv::Mat gray, color;
    cv::cvtColor(bgr, gray, cv::COLOR_BGR2GRAY);
    cv::applyColorMap(gray, color, cv::COLORMAP_JET);
    bgr = color;
}

void applyBgr(cv::Mat &bgr, VideoEffects::Type type)
{
    switch (type) {
    case VideoEffects::Grayscale:  doGrayscale(bgr);  break;
    case VideoEffects::Binary:     doBinary(bgr);     break;
    case VideoEffects::Beauty:     doBeauty(bgr);     break;
    case VideoEffects::Sharpen:    doSharpen(bgr);    break;
    case VideoEffects::EdgeDetect: doEdgeDetect(bgr); break;
    case VideoEffects::Invert:     doInvert(bgr);     break;
    case VideoEffects::Emboss:     doEmboss(bgr);     break;
    case VideoEffects::Glitch:     doGlitch(bgr);     break;
    case VideoEffects::Heatmap:    doHeatmap(bgr);    break;
    default: break;
    }
}

/// 上一帧耗时，供调用方做诊断日志
qint64 g_lastCostNs = 0;

} // namespace

namespace VideoEffects {

const char *displayName(Type type)
{
    switch (type) {
    case None:       return "无特效";
    case Grayscale:  return "灰度";
    case Binary:     return "黑白文档";
    case Beauty:     return "美颜";
    case Sharpen:    return "锐化";
    case EdgeDetect: return "边缘检测";
    case Invert:     return "反色";
    case Emboss:     return "浮雕";
    case Glitch:     return "故障艺术";
    case Heatmap:    return "热成像";
    default:         return "未知";
    }
}

void apply(QImage &image, Type type, int strength)
{
    if (type == None || type == Count || image.isNull()) {
        return;
    }

    strength = qBound(0, strength, 100);
    if (strength == 0) {
        return;     // 强度 0 等于关特效，连颜色空间转换都可以省
    }

    // 编码器只接受 RGB888，CameraCapturer 也已统一成这个格式。
    // 万一将来有人改了上游格式，这里直接跳过而不是猜格式——
    // 猜错会得到花色画面，比没特效更难排查。
    if (image.format() != QImage::Format_RGB888) {
        qWarning("VideoEffect: 输入帧不是 RGB888，跳过特效（实际格式 %d）",
                 int(image.format()));
        return;
    }

    QElapsedTimer timer;
    timer.start();

    try {
        // 直接引用 QImage 内存。bits() 非 const 版本会 detach，
        // 所以即便上游 QImage 与缓存共享也安全。
        cv::Mat rgb(image.height(), image.width(), CV_8UC3,
                    image.bits(), image.bytesPerLine());

        cv::Mat bgr;
        cv::cvtColor(rgb, bgr, cv::COLOR_RGB2BGR);

        // 只有需要按比例混合时才留一份原图，满强度时零额外开销
        cv::Mat original;
        if (strength < 100) {
            original = bgr.clone();
        }

        applyBgr(bgr, type);

        // 强度 = 特效结果与原图的线性混合。
        // 对参数型特效（马赛克块大小之类）不是精确控制，但胜在十档特效语义统一，
        // 而且"浓度"这个说法老师一看就懂。
        if (!original.empty()) {
            cv::addWeighted(bgr, strength / 100.0, original, 1.0 - strength / 100.0, 0, bgr);
        }

        // 写回原内存：尺寸/类型不变，带 step 的输出 OpenCV 支持
        cv::cvtColor(bgr, rgb, cv::COLOR_BGR2RGB);
    } catch (const cv::Exception &e) {
        // 处理失败时 image 可能已被部分修改，但保持可用即可。
        // 不能把异常抛到事件循环——那会让整个客户端直接退出。
        qWarning("VideoEffect: OpenCV 异常，本帧特效跳过: %s", e.what());
    }

    g_lastCostNs = timer.nsecsElapsed();
}

double lastCostMs()
{
    return double(g_lastCostNs) / 1e6;
}

} // namespace VideoEffects

