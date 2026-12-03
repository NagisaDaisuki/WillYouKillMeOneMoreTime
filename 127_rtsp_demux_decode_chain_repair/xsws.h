#pragma once

// 【说明】这是"头文件零 FFmpeg 依赖"规则的两个例外之一：
// XSws 的成员里有 SwsContext*，构造函数/内联函数还可能用到 AVFrame 的字段，
// 所以这里必须拿到完整定义，不能只靠前置声明。
// 其余公共依赖（mutex、日志、工具函数）仍然来自 xtools.h。
#include "xtools.h"

extern "C" {
#include <libavutil/frame.h>
#include <libswscale/swscale.h>
}

#ifdef _MSC_VER
#pragma comment(lib, "avutil.lib")	// avformat/avcodec 已在 xtools.h 里统一声明
#pragma comment(lib, "swscale.lib")
#endif

class XSws
{
public:
	XSws() = default;
	~XSws();
	
	// 禁止拷贝
	XSws(const XSws&) = delete;
	XSws& operator=(const XSws&) = delete;
	
	/// <summary>
	/// 缩放并转换格式
	/// </summary>
	/// <param name="in_frame">输入的解码帧</param>
	/// <param name="out_frame">输出的缩放帧（空间由本类自动分配）</param>
	/// <param name="dst_w">目标宽度</param>
	/// <param name="dst_h">目标高度</param>
	/// <param name="dst_fmt">目标像素格式</param>
	/// <returns>成功返回 true</returns>
	bool Scale(const AVFrame* in_frame, AVFrame* out_frame, int dst_w,
		int dst_h, AVPixelFormat dst_fmt);
private:
	
	SwsContext* sws_ctx_ = nullptr;
	
	// 记录上一次的输入参数，用于判断还是否需要重新创建上下文
	int last_src_w_ = 0;
	int last_src_h_ = 0;
	AVPixelFormat last_src_fmt_ = AV_PIX_FMT_NONE;
	
	std::mutex mtx_;
};

