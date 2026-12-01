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
	AVFormatContext* c = nullptr;

	AVDictionary* opts = nullptr;
	av_dict_set(&opts, "rtsp_transport", "tcp", 0); // 传输媒体流为 tcp协议，默认 udp
	av_dict_set(&opts, "stimeout", "1000000", 0); // 连接超时一秒

	// 打开封装上下文
	auto re = avformat_open_input(&c, url, NULL,
		&opts); // 选择项后面 rtsp设置 
	if (opts)
		av_dict_free(&opts);
	BERR(re);

	// 获取媒体信息
	re = avformat_find_stream_info(c, NULL);
	BERR(re);

	// 打印输入封装信息
	av_dump_format(c, 0, url, 0); // 设定输出上下文 0
	return c;
}

bool XDemux::Read(AVPacket* pkt)
{
	std::unique_lock<std::mutex> lock(mux_);
	if (!c_)
		return false;
	auto re = av_read_frame(c_, pkt);
	BERR(re);
	// 每次读一帧计时
	last_time_ms_ = NowMs();
	return true;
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


