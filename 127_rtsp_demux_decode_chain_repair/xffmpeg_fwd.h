#pragma once

// ============================================================================
//  xffmpeg_fwd.h —— FFmpeg 类型的"唯一一份"前置声明
//
//  【职责边界】
//  本文件只做一件事：把工程里用到的 FFmpeg 类型集中声明一次。
//  它不是"万能工具箱"，不许往里加业务类、工具函数、标准库 include。
//  谁需要 FFmpeg 类型，就 include 本文件；需要完整定义（要访问结构体成员、
//  调 FFmpeg 函数）的 .cpp 才 include 真正的 FFmpeg 头。
//
//  【为什么单独一份，而不是散在各头文件里】
//  原来每个头自己写一遍 `struct AVPacket;`，xcodec.h 漏了 AVFrame 一条，
//  结果 MSVC 报出 349 条 "不是 XAVPacketList::XFormat 的成员"。
//  声明集中维护 = 只漏一次（而且漏了编译不过的地方很明确），
//  散着维护 = 每个文件都可能漏一次。
//
//  【和 xtools.h 的关系】
//      xffmpeg_fwd.h   纯声明，零依赖，可以被任何头 include
//      xtools.h        include 它 + 日志 + 工具函数 + XThread/XPara/XAVPacketList
//      xformat.h 等业务头  include 自己需要的标准库 + 直接基类头
//
//  【链接库不放这里】
//  以前用 #pragma comment(lib, ...) 在头文件里"顺手"声明依赖库，
//  属于副作用式构建配置：看代码看不出链接了什么，换构建系统就失效。
//  现在统一放在 .vcxproj 的「附加依赖项」里：
//      avformat.lib; avcodec.lib; avutil.lib; swscale.lib
// ============================================================================

// 容器 / 协议
struct AVFormatContext;		// 封装/解封装上下文
struct AVInputFormat;		// 输入格式
struct AVOutputFormat;		// 输出格式
struct AVIOContext;			// I/O 上下文
struct AVDictionary;		// 打开选项（av_dict_*）

// 流与编解码
struct AVStream;			// 流（遍历 streams 时需要完整定义，仅在 .cpp 里）
struct AVCodecParameters;	// 音视频参数
struct AVCodecContext;		// 编解码上下文
struct AVCodec;				// 编解码器

// 数据
struct AVPacket;			// 压缩数据包（责任链上传输的就是它）
struct AVFrame;				// 解码后的原始帧
struct AVRational;			// 时间基 {num, den}

// 图像处理
struct SwsContext;			// 缩放/像素格式转换上下文（xsws.h 用）
