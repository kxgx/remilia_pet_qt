// gifascii.h — 彩蛋命令：在终端里用字符动态播放桌宠待机 GIF
#pragma once

#include <QString>

namespace GifAscii
{
// loops: 播放轮数（1–20）；columns: 0 表示按终端大小自动选择，否则 16–120。
// 成功返回 0；GIF 读取或终端输出失败时返回 1 并写入 error。
int play(int loops, int columns, QString *error);
} // namespace GifAscii
