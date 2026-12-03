#pragma once

// 【修复-依赖】原来这里重复前置声明了 AVCodecContext/AVPacket/AVFrame，
// 其中 AVPacket 还写了两遍；这些声明已经在 xtools.h 里统一维护。
#include "xtools.h"
#include "xcodec.h"		// 直接基类 XCodec

class XEncode : public XCodec
{
public:
	///////////////////////////////////////////////
	/// 编码数据 线程安全 每次新创建 AVPacket
	/// @para frame 空间由用户维护
	/// @return 失败返回 nullptr, 返回的 AVPacket 用户需要
	/// av_packet_free() 清理
	///////////////////////////////////////////////
	AVPacket* Encode(const AVFrame* frame);

	
	///////////////////////////////////////////////
	/// 返回所有编码缓冲中的 AVPacket
	///////////////////////////////////////////////
	std::vector<AVPacket*> End();
};

