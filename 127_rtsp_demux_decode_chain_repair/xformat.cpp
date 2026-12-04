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
// 【修复-依赖】avformat/avcodec/avutil 的 #pragma comment 已统一放在 xtools.h 里，
// 这里不再重复。（重复声明不会报错，但统一之后"少链接了哪个库"很好排查。）
// PrintErr() 的声明也来自 xtools.h —— 原文件在这里又写了一遍
// `void PrintErr(int err);`，属于重复声明，容易和实现不同步。

// 超时中断回调
// 【注意】FFmpeg 会在 av_read_frame / avformat_open_input 内部调用它，
// 也就是说调用方的 mux_ 还锁着。这里只能碰原子量，不能加任何锁。
static int TimeoutCallback(void* para)
{
	auto xf = (XFormat*)para;
	if (xf->IsTimeout()) return 1;	// 如果超时退出Read
	// std::cout << "TimeoutCallback" << std::endl;
	return 0;	// 正常阻塞
}

// 【新增】把"安装超时回调"抽出来，让 XDemux::Open 也能在
// avformat_open_input 之前就装上回调（原来只有 set_c 里装，
// 打开一个不通的地址会阻塞到系统 TCP 超时，几十秒都退不出来）
void XFormat::ApplyInterrupt(AVFormatContext* c)
{
	if (!c) return;
	AVIOInterruptCB cb = { TimeoutCallback, this };
	c->interrupt_callback = cb;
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
	std::shared_ptr<XPara> re;
	std::unique_lock<std::mutex> lock(mux_);

	// 【修复】原来 int index = video_index(); 放在加锁之前，
	// 而 video_index_ 正好是被 set_c() 在锁内改写的 —— 锁等于没起作用。
	// 这里把读取挪进锁内，并且额外做 nb_streams 边界检查。
	if (!c_) return re;
	int index = video_index_;
	if (index < 0 || index >= (int)c_->nb_streams) return re;

	re.reset(XPara::Create());
	*re->time_base = c_->streams[index]->time_base;
	avcodec_parameters_copy(re->para, c_->streams[index]->codecpar);
	return re;
}

// 设置上下文
void XFormat::set_c(AVFormatContext* c) 
{
	std::unique_lock<std::mutex> lock(mux_);

	// 【修复】同一个上下文重复设置直接返回。
	// 原实现会先把 c_ 关掉（释放），再把同一个指针赋回去 —— 得到的是野指针。
	if (c_ == c) return;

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
		ApplyInterrupt(c_);
	}

	// 用于区分是否有音频或视频流
	// 在流创建的时候一定要设置流参数类型(AVMEDIA_TYPE_VIDEO/AUDIO)
	audio_index_ = -1;
	video_index_ = -1;

	for (int i = 0; i < c_->nb_streams; ++i) 
	{
		// 视频
		if (c_->streams[i]->codecpar->codec_type == AVMEDIA_TYPE_VIDEO) 
		{
			video_index_ = i;
			video_time_base_ = {c_->streams[i]->time_base.num, c_->streams[i]->time_base.den}; // 顺便把真实时间基记录下来
			video_codec_id_ = c_->streams[i]->codecpar->codec_id;
		}
		// 音频
		else if (c_->streams[i]->codecpar->codec_type == AVMEDIA_TYPE_AUDIO) 
		{
			audio_index_ = i;
			audio_time_base_ = {c_->streams[i]->time_base.num, c_->streams[i]->time_base.den};
		}
	}
}

bool XFormat::RescaleTime(AVPacket* pkt, long long offset_pts, XRational time_base)
{
	std::unique_lock<std::mutex> lock(mux_);
	if (!c_) return false;
	auto out_stream = c_->streams[pkt->stream_index];
	AVRational in_time_base = {time_base.num, time_base.den};

	// 1. 处理 PTS
	if (pkt->pts != AV_NOPTS_VALUE)
	pkt->pts = av_rescale_q_rnd(pkt->pts - offset_pts, in_time_base,
		out_stream->time_base, (AVRounding)(AV_ROUND_NEAR_INF | AV_ROUND_PASS_MINMAX));

	// 2. 处理 DTS
	if (pkt->dts != AV_NOPTS_VALUE)
	pkt->dts = av_rescale_q_rnd(pkt->dts - offset_pts, in_time_base,
		out_stream->time_base, (AVRounding)(AV_ROUND_NEAR_INF | AV_ROUND_PASS_MINMAX));

	// 3. 如果 DTS无效，尝试使用 PTS补偿
	if (pkt->dts == AV_NOPTS_VALUE && pkt->pts != AV_NOPTS_VALUE)
		pkt->dts = pkt->pts;

	// 4. 如果 PTS依然无效，用 DTS补偿
	if (pkt->pts == AV_NOPTS_VALUE && pkt->dts != AV_NOPTS_VALUE)
		pkt->pts = pkt->dts;
	
	pkt->duration = av_rescale_q(pkt->duration, in_time_base, out_stream->time_base);
	pkt->pos = -1;

	return true;
}


// 设定超时时间
void XFormat::set_time_out_ms(int ms)
{
	std::unique_lock<std::mutex> lock(mux_); 
	this->time_out_ms_ = ms;
	// 设定回调函数，处理超时退出
	if (c_)
	{
		ApplyInterrupt(c_);
	}
}
