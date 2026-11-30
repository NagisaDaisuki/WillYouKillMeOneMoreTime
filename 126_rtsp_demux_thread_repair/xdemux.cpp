#include "xdemux.h"
#include "xtools.h"
#include <iostream>
#include <thread>
extern "C" {
#include <libavformat/avformat.h>
}

// 预处理命令导入库
#pragma comment(lib, "avformat.lib")

AVFormatContext* XDemux::Open(const char* url)
{
	// 自己分配上下文，才能在 avformat_open_input 之前挂中断回调，
	// 让连接阶段和 find_stream_info 阶段也受超时控制。
	AVFormatContext* c = avformat_alloc_context();
	if (!c)
		return nullptr;

	AttachInterrupt(c);
	last_time_ms_.store(NowMs(), std::memory_order_relaxed);

	auto re = avformat_open_input(&c, url, NULL, NULL);
	if (re < 0)
	{
		PrintErr(re);
		// 失败时 avformat_open_input 会释放传入的上下文并置空
		return nullptr;
	}

	re = avformat_find_stream_info(c, NULL);
	if (re < 0)
	{
		PrintErr(re);
		avformat_close_input(&c);
		return nullptr;
	}

	// 打印输入封装信息
	av_dump_format(c, 0, url, 0);
	return c;
}

bool XDemux::Read(AVPacket* pkt)
{
	std::unique_lock<std::mutex> lock(mux_);
	if (!c_)
		return false;

	auto re = av_read_frame(c_, pkt);

	// 无论成功还是失败都刷新计时：
	// 失败时不刷新会让旧时间戳导致下一次读被立即判定超时。
	last_time_ms_.store(NowMs(), std::memory_order_relaxed);

	if (re != 0)
	{
		PrintErr(re);
		return false;
	}
	return true;
}

bool XDemux::Seek(long long pts, int stream_index)
{
	std::unique_lock<std::mutex> lock(mux_);
	if (!c_)
		return false;
	auto re = av_seek_frame(c_, stream_index, pts, AVSEEK_FLAG_FRAME | AVSEEK_FLAG_BACKWARD);
	if (re != 0)
	{
		PrintErr(re);
		last_time_ms_.store(NowMs(), std::memory_order_relaxed);
		return false;
	}
	last_time_ms_.store(NowMs(), std::memory_order_relaxed);
	return true;
}
