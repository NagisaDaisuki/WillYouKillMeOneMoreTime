#include "xformat.h"	
#include "xtools.h"
#include <iostream>
#include <thread>
extern "C" {
#include <libavformat/avformat.h>
#include <libavutil/avutil.h>
#include <libavcodec/avcodec.h>
}

// 预处理命令导入库
#pragma comment(lib, "avformat.lib")
#pragma comment(lib, "avutil.lib")
#pragma comment(lib, "avcodec.lib")

void PrintErr(int err);

static int TimeoutCallback(void* para)
{
	auto xf = (XFormat*)para;
	if (xf->IsTimeout()) return 1;	// 如果超时退出Read
	// std::cout << "TimeoutCallback" << std::endl;
	return 0;	// 正常阻塞
}

/// <summary>
/// 复制参数，线程安全
/// </summary>
/// <param name="stream_index">对应c_streams 下标</param>
/// <param name="dst">输出参数</param>
/// <returns>是否成功</returns>
bool XFormat::CopyPara(int stream_index, AVCodecParameters* dst)
{
	std::unique_lock<std::mutex> lock(mux_);
	if (!c_) // 上下文没有设定
		return false;
	// 索引不正确 
	// 必须是 >= c_->nb_streams 等于nb_streams 也会越界
	if (stream_index < 0 || stream_index >= c_->nb_streams)
		return false;
	auto re = avcodec_parameters_copy(dst, c_->streams[stream_index]->codecpar);
	if (re < 0)
		return false;
	return true;
}

bool XFormat::CopyPara(int stream_index, AVCodecContext* dst)
{
	std::unique_lock<std::mutex> lock(mux_);
	if (!c_) // 上下文没有设定
		return false;
	// 索引不正确 
	// 必须是 >= c_->nb_streams 等于nb_streams 也会越界
	if (stream_index < 0 || stream_index >= c_->nb_streams)
		return false;
	auto re = avcodec_parameters_to_context(dst, c_->streams[stream_index]->codecpar);
	if (re < 0)
		return false;
	return true;
}


std::shared_ptr<XPara> XFormat::CopyVideoPara()
{
	int index = video_index();
	std::shared_ptr<XPara> re;
	std::unique_lock<std::mutex> lock(mux_);
	if (index < 0 || !c_) return re;
	re.reset(XPara::Create());
	*re->time_base = c_->streams[index]->time_base;
	avcodec_parameters_copy(re->para,c_->streams[index]->codecpar);
	return re;
}

std::shared_ptr<XPara> XFormat::CopyAudioPara()
{
	int index = audio_index();
	std::shared_ptr<XPara> re;
	std::unique_lock<std::mutex> lock(mux_);
	if (index < 0 || !c_) return re;
	re.reset(XPara::Create());
	*re->time_base = c_->streams[index]->time_base;
	avcodec_parameters_copy(re->para,c_->streams[index]->codecpar);
	return re;

}

// 设置上下文
void XFormat::set_c(AVFormatContext* c) 
{
	std::unique_lock<std::mutex> lock(mux_);
	if (c_) // 清理原值
	{
		if (c_->iformat) // 如果是输入上下文
		{
			avformat_close_input(&c_);
		}
		else if (c_->oformat) // 如果是输出上下文 
		{
			if (c_->pb)
				avio_closep(&c_->pb); // 清理IO上下文
			avformat_free_context(c_);
		}
		else 
		{
			avformat_close_input(&c_);
		}
	}
	c_ = c; // 直接赋值

	// 如果是资源释放
	if (!c_)
	{
		is_connected_ = false;
		return;
	}

	is_connected_ = true;
	// 计时 用于超时判断
	last_time_ms_ = NowMs();

	// 设置超时处理回调函数
	if (time_out_ms_ > 0)  // 如果超时时间大于0
	{
		AVIOInterruptCB cb = {TimeoutCallback, this};
		c_->interrupt_callback = cb;
	}

	// 用于区分是否有音频或视频流
	// 在流创建的时候一定要设置流参数类型(AVMEDIA_TYPE_VIDEO/AUDIO)
	audio_index_ = -1;
	video_index_ = -1;

	for (int i = 0; i < c->nb_streams; ++i) 
	{
		// 视频
		if (c->streams[i]->codecpar->codec_type == AVMEDIA_TYPE_VIDEO) 
		{
			video_index_ = i;
			video_time_base_ = {c->streams[i]->time_base.num, c->streams[i]->time_base.den}; // 顺便把真实时间基记录下来
			video_codec_id_ = c->streams[i]->codecpar->codec_id;
		}
		// 音频
		else if (c->streams[i]->codecpar->codec_type == AVMEDIA_TYPE_AUDIO) 
		{
			audio_index_ = i;
			audio_time_base_ = {c->streams[i]->time_base.num, c->streams[i]->time_base.den};
		}
	}
}

bool XFormat::RescaleTime(AVPacket* pkt, long long offset_pts, AVRational* time_base)
{
	if (!pkt || !time_base) return false;
	std::unique_lock<std::mutex> lock(mux_);
	if (!c_) return false;
	auto out_stream = c_->streams[pkt->stream_index];

	// 1. 处理 PTS
	if (pkt->pts != AV_NOPTS_VALUE)
	pkt->pts = av_rescale_q_rnd(pkt->pts - offset_pts, *time_base,
		out_stream->time_base, (AVRounding)(AV_ROUND_NEAR_INF | AV_ROUND_PASS_MINMAX));

	// 2. 处理 DTS
	if (pkt->dts != AV_NOPTS_VALUE)
	pkt->dts = av_rescale_q_rnd(pkt->dts - offset_pts, *time_base,
		out_stream->time_base, (AVRounding)(AV_ROUND_NEAR_INF | AV_ROUND_PASS_MINMAX));

	// 3. 如果 DTS无效，尝试使用 PTS补偿
	if (pkt->dts == AV_NOPTS_VALUE && pkt->pts != AV_NOPTS_VALUE)
		pkt->dts = pkt->pts;

	// 4. 如果 PTS依然无效，用 DTS补偿
	if (pkt->pts == AV_NOPTS_VALUE && pkt->dts != AV_NOPTS_VALUE)
		pkt->pts = pkt->dts;
	
	pkt->duration = av_rescale_q(pkt->duration, *time_base, out_stream->time_base);
	pkt->pos = -1;

	return true;

}

bool XFormat::RescaleTime(AVPacket* pkt, long long offset_pts, XRational time_base)
{
	AVRational in_time_base = {time_base.num, time_base.den};
	return RescaleTime(pkt, offset_pts, &in_time_base);
}


// 设定超时时间
void XFormat::set_time_out_ms(int ms)
{
	std::unique_lock<std::mutex> lock(mux_); 
	this->time_out_ms_ = ms;
	// 设定回调函数，处理超时退出
	if (c_)
	{
		AVIOInterruptCB cb = { TimeoutCallback, this };
		c_->interrupt_callback = cb;
	}
}
