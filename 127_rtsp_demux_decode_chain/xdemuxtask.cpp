#include "xdemuxtask.h"
extern "C" {
#include <libavformat/avformat.h>
}

bool XDemuxTask::Open(std::string url, int timeout_ms)
{
	LOGDEBUG("XDemuxTask::Open begin: ")
	demux_.set_c(nullptr); // 断开之前的连接

	this->url_ = url;
	this->timeout_ms_ = timeout_ms;
	// 设置超时时间
	demux_.set_time_out_ms(timeout_ms);
	auto c = demux_.Open(url.c_str());
	// 打开失败
	if (!c) return false;
	demux_.set_c(c);
	LOGDEBUG("XDemuxTask::Open end.")
	return true;
}

void XDemuxTask::Main()
{
	AVPacket* pkt = av_packet_alloc();
	while (!is_exit_)
	{
		if (!demux_.Read(pkt)) 
		{
			// 读取失败
			std::cout << "-" << std::flush;
			// 如果未建立连接（连接断开建立重新连接（超时重连）））
			if (!demux_.is_connected())
			{
				Open(url_,timeout_ms_);
			}
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
			continue;
		}
		std::cout << "." << std::flush;
		Next(pkt); // 成功解封装得到 pkt时调用责任链下一个节点Do函数处理
		av_packet_unref(pkt); // 引用计数减一
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}
	
	av_packet_free(&pkt);
}
