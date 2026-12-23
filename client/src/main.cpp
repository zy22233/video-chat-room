/**
 * @file    main.cpp
 * @brief   视频会议客户端程序入口
 * @author  heqingde (911683831@qq.com)
 * @date    2025-07-19
 */
#include <QApplication>
#include "MainWindow.h"

int main(int argc, char *argv[]) {
    QApplication app(argc, argv);
    // 设置应用程序信息
    QApplication::setApplicationName("视频会议系统");
    QApplication::setOrganizationName("VideoMeeting");

    MainWindow w;
    w.show();
    return app.exec();
}
