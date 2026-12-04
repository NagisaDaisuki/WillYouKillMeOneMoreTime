#pragma once

// 【依赖】<vector> 用于 End()；AVPacket/AVFrame 的前置声明来自 xffmpeg_fwd.h。
// 原来这里重复前置声明了 AVCodecContext/AVPacket/AVFrame（AVPacket 还写了两遍），
// 已删除：重复声明维护不当时会和真实定义不同步。
#include <vector>

#include "xffmpeg_fwd.h"
#include "xcodec.h"		// 直接基类 XCodec（已带出 xtools.h）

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

