#include "xmux.h"
#include <iostream>
#include <thread>
extern "C" {
#include <libavformat/avformat.h>
}

// 预处理命令导入库
#pragma comment(lib, "avformat.lib")

void XMux::set_src_video_time_base(AVRational* tb)
{
	if (!tb) return;

	std::unique_lock<std::mutex> lock(mux_);
	if (!src_video_time_base_)
		src_video_time_base_ = new AVRational();
	src_video_time_base_->num = tb->num;
	src_video_time_base_->den = tb->den;
}

void XMux::set_src_audio_time_base(AVRational* tb)
{	if (!tb) return;

	std::unique_lock<std::mutex> lock(mux_);
	if (!src_audio_time_base_)
		src_audio_time_base_ = new AVRational();
	src_audio_time_base_->num = tb->num;
	src_audio_time_base_->den = tb->den;
}

XMux::~XMux() 
{
	std::unique_lock<std::mutex> lock(mux_);
	if (src_video_time_base_)
	{
		delete src_video_time_base_;
		src_video_time_base_ = nullptr;
	}
	if (src_audio_time_base_)
	{
		delete src_audio_time_base_;
		src_audio_time_base_ = nullptr;
	}
}
/// <summary>
/// 打开封装
/// 创建输出上下文，为上下文添加视频音频流
/// </summary>
/// <param name="url">地址</param>
/// <returns></returns>
AVFormatContext* XMux::Open(const char* url,
		AVCodecParameters* video_para,
        AVCodecParameters* audio_para)
{
	AVFormatContext* c = nullptr;
	// 创建上下文
	// 直接通过 url推断格式
	auto re = avformat_alloc_output_context2(&c, NULL, NULL, url);
	BERR(re);
	

	// 添加 视频音频流
	if (video_para)
	{
		auto vs = avformat_new_stream(c, NULL);	// 视频流
		avcodec_parameters_copy(vs->codecpar, video_para);
	}
	if (audio_para)
	{
		auto as = avformat_new_stream(c,NULL);	// 音频流
		avcodec_parameters_copy(as->codecpar, audio_para);
	}
	
	// 打开IO
	// url 写入文件
	re = avio_open(&c->pb, url, AVIO_FLAG_WRITE);
	BERR(re);
	
	// 打印输出上下文信息
	// av_dump_format(c, 0, url, 1); // 设定输出上下文 1

	return c;
}

bool XMux::WriteHeader()
{	
	std::unique_lock<std::mutex> lock(mux_);
	if (!c_) // 上下文没有设定
		return false;
	auto re = avformat_write_header(c_, nullptr);
	BERR(re);
	// 打印输出上下文
	av_dump_format(c_, 0, c_->url, 1);
	this->begin_video_pts_ = -1; // 原视频开始 pts
	this->begin_audio_pts_ = -1; // 原音频开始 pts
	return true;
}

bool XMux::Write(AVPacket* pkt)
{
	if (!pkt) return false;
	std::unique_lock<std::mutex> lock(mux_);
	if (!c_)
		return false;
	// 没读取到 pts 重构考虑通过 duration 计算
	if (pkt->pts == AV_NOPTS_VALUE)
	{
		pkt->pts = 0;
		pkt->dts = 0;
	}
	if (pkt->stream_index == video_index_)
	{
		if (begin_video_pts_ < 0)
		{
			begin_video_pts_ = pkt->pts;
		}
		lock.unlock(); // 进入 RescaleTime 可能会再次加锁，避免死锁
		RescaleTime(pkt, begin_video_pts_, src_video_time_base_);
		lock.lock();
	}
	else if (pkt->stream_index == audio_index_)
	{
		if (begin_audio_pts_ < 0)
		{
			begin_audio_pts_ = pkt->pts;
		}
		lock.unlock(); // 进入 RescaleTime 可能会再次加锁，避免死锁
		RescaleTime(pkt, begin_audio_pts_, src_audio_time_base_);
		lock.lock();
	}
	// 打印当前写入 pts
	std::cout << pkt->pts << " " << std::flush;

	// 写入一帧数据，内部缓冲排序 dts, 通过 pkt = null 可以写入缓冲
	auto re = av_interleaved_write_frame(c_,pkt);
	BERR(re);
	return true;
}

bool XMux::WriteEnd()
{
	std::unique_lock<std::mutex> lock(mux_);
	if (!c_)
		return false;
	// 写入缓冲
	av_interleaved_write_frame(c_, NULL);
	// 写入 尾部trailer
	// MP4 的 moov 索引头是在写入文件尾时才正式生成并刷入磁盘
	auto re = av_write_trailer(c_);
	BERR(re);
	return true;
}
