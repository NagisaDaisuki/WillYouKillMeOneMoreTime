#include "xdemux.h"
#include "xtools.h"
#include <iostream>
#include <thread>
#include <sstream>
#include <string>
extern "C" {
#include <libavformat/avformat.h>
}

// 预处理命令导入库
#pragma comment(lib, "avformat.lib")

AVFormatContext* XDemux::Open(const char* url, int connect_timeout_ms)
{
	if (!url) return nullptr;
	if (connect_timeout_ms <= 0) connect_timeout_ms = 5000;

	// 连接阶段用"连接超时"，打开成功之后由上层再切回"读超时"
	time_out_ms_ = connect_timeout_ms;
	ResetTimeout();

	// 【修复1】先分配上下文，才能赶在 avformat_open_input 之前把超时回调装上。
	// 原实现是 avformat_open_input(&c, url, ...) 之后才在 set_c 里装回调，
	// 于是"连接 + find_stream_info"这一段完全是裸的：
	// 连一个不通的 RTSP 地址会一直阻塞到系统 TCP 超时（几十秒），
	// 而且这段时间里 Stop() 也打不断线程。
	AVFormatContext* c = avformat_alloc_context();
	if (!c)
	{
		LOGERROR("XDemux::Open: avformat_alloc_context failed");
		return nullptr;
	}
	ApplyInterrupt(c);

	AVDictionary* opts = nullptr;
	av_dict_set(&opts, "rtsp_transport", "tcp", 0); // 传输媒体流为 tcp协议，默认 udp

	// 【修复2】超时选项。
	//  - stimeout 从 FFmpeg 5.0 起标记废弃，6.x 已经移除（"Option not found"）
	//  - 新版本统一用 rw_timeout（单位微秒）
	// 两个键都设：老版本认 stimeout，新版本认 rw_timeout，多出来的键不会报错，
	// 只会以"未匹配选项"的形式留在字典里。
	std::string us = std::to_string((long long)connect_timeout_ms * 1000);
	av_dict_set(&opts, "stimeout", us.c_str(), 0);
	av_dict_set(&opts, "rw_timeout", us.c_str(), 0);

	// 打开封装上下文
	int re = avformat_open_input(&c, url, NULL, &opts);
	if (opts)
		av_dict_free(&opts);
	if (re != 0)
	{
		std::stringstream ss;
		ss << "XDemux::Open: avformat_open_input failed: " << url;
		LOGERROR(ss.str());
		PrintErr(re);
		// 失败时 FFmpeg 已经把 c 释放并把指针置空，这里不需要也不应该再 close
		return nullptr;
	}

	// 获取媒体信息（同样受上面装的中断回调保护）
	re = avformat_find_stream_info(c, NULL);
	if (re < 0)
	{
		LOGERROR("XDemux::Open: avformat_find_stream_info failed");
		PrintErr(re);
		avformat_close_input(&c);
		return nullptr;
	}

	// 打印输入封装信息
	av_dump_format(c, 0, url, 0); // 设定输出上下文 0
	return c;
}

int XDemux::Read(AVPacket* pkt)
{
	if (!pkt) return XREAD_ERROR;

	std::unique_lock<std::mutex> lock(mux_);
	if (!c_)
		return XREAD_ERROR;

	auto re = av_read_frame(c_, pkt);

	// 【修复3】三态返回：
	// EAGAIN 说明只是暂时没有数据（内部缓冲空/还没到下一帧），连接是好的，
	// 上层应该等一会儿再读，绝不能当断线去重连。
	if (re == AVERROR(EAGAIN))
		return XREAD_AGAIN;

	if (re < 0)
	{
		last_error_ = re;

		// 【修复4】最关键的一处：任何读错误都直接标记为"未连接"。
		// 原实现里 is_connected_ 只有在 IsTimeout() 里才会被置 false，
		// 而 TCP 被 RST、对端发 TEARDOWN 时 av_read_frame 是"立刻返回错误"的，
		// 中断回调根本不会被调用 —— 于是 is_connected_ 一直是 true，
		// 上层判断 !is_connected() 永远不成立，永远不会重连，
		// 只会以 1ms 的节奏无限打印 "-"。
		is_connected_ = false;

		// AVERROR_EXIT 是我们自己的超时回调主动中断的，不必刷屏
		if (re != AVERROR_EXIT)
			PrintErr(re);
		return XREAD_ERROR;
	}

	// 每次读一帧计时
	last_time_ms_ = NowMs();
	return XREAD_OK;
}

bool XDemux::Seek(long long pts, int stream_index)
{
	std::unique_lock<std::mutex> lock(mux_);
	if (!c_)
		return false;
	auto re = av_seek_frame(c_, stream_index, pts, AVSEEK_FLAG_FRAME | AVSEEK_FLAG_BACKWARD);
	BERR(re);
	return true;
}
