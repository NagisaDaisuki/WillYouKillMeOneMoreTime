#include "xmuxtask.h"
#include <chrono>
extern "C" {
#include <libavformat/avformat.h>
}
#pragma comment(lib, "avformat.lib")

void XMuxTask::Main()
{
	if (!xmux_.WriteHeader()) // 写入头部信息，失败就不要继续写了
	{
		LOGERROR("XMuxTask::Main WriteHeader failed!");
		is_exit_ = true;		// 通知上游不要再送数据
		xmux_.set_c(nullptr);
		return;
	}

	for (;;)
	{
		AVPacket* pkt = nullptr;
		{
			// 只在队列上加锁，等到有数据或者要求退出
			std::unique_lock<std::mutex> lock(mux_);
			cv_.wait_for(lock, std::chrono::milliseconds(20),
				[this] { return is_exit_ || !pkts_.empty(); });

			if (pkts_.empty())
			{
				if (is_exit_) break;	// 队列排空且要求退出，才真正结束
				continue;
			}
			pkt = pkts_.front();
			pkts_.pop_front();
		}

		// 时间基换算放在锁外，而且必须在 WriteHeader 之后
		// （mp4 封装器会在写头时改写流的 time_base，所以要按写头后的值换算）
		if (pkt->stream_index == video_dst_index_ && video_dst_index_ >= 0)
		{
			if (video_begin_pts_ < 0)
				video_begin_pts_ = (pkt->dts != AV_NOPTS_VALUE) ? pkt->dts : pkt->pts;
			xmux_.RescaleTime(pkt, video_begin_pts_, video_src_time_base_);
		}
		else if (pkt->stream_index == audio_dst_index_ && audio_dst_index_ >= 0)
		{
			if (audio_begin_pts_ < 0)
				audio_begin_pts_ = (pkt->dts != AV_NOPTS_VALUE) ? pkt->dts : pkt->pts;
			xmux_.RescaleTime(pkt, audio_begin_pts_, audio_src_time_base_);
		}

		xmux_.Write(pkt);			// 写盘也在锁外，避免阻塞解封装线程
		av_packet_free(&pkt);		// 写入后释放 pkt 内存，避免内存泄漏

		// 打印进度：W 表示写入一个包，每 50 个包打印一次队列长度
		// queue 长期是 0  -> 是解封装那边没送上来
		// queue 长期顶满 -> 是封装写盘跟不上
		written_++;
		if ((written_ % 50) == 0)
		{
			std::cout << "[mux] written=" << written_;
			{
				std::unique_lock<std::mutex> lock(mux_);
				std::cout << " queue=" << pkts_.size();
			}
			std::cout << std::endl;
		}
		else
		{
			std::cout << "W" << std::flush;
		}
	}
	xmux_.WriteEnd();
	xmux_.set_c(nullptr); // 断开连接
}

bool XMuxTask::Open(const char* url,
	AVCodecParameters* video_para,
	AVRational* video_time_base,
	AVCodecParameters* audio_para,
	AVRational* audio_time_base,
	int video_src_index,
	int audio_src_index)
{
	auto c = xmux_.Open(url, video_para, audio_para);
	if (!c) return false;
	xmux_.set_c(c);
	xmux_.set_src_video_time_base(video_time_base);
	xmux_.set_src_audio_time_base(audio_time_base);

	// 输出流索引由 XMux::Open 里加流的顺序决定（先视频后音频），
	// 和解封装里的索引不一定相同，必须单独记录
	video_dst_index_ = (video_para && xmux_.video_index() >= 0) ? xmux_.video_index() : -1;
	audio_dst_index_ = (audio_para && xmux_.audio_index() >= 0) ? xmux_.audio_index() : -1;

	video_src_index_ = video_src_index;
	audio_src_index_ = audio_src_index;
	video_src_time_base_ = video_time_base
		? XRational{ video_time_base->num, video_time_base->den } : XRational{ 0, 1 };
	audio_src_time_base_ = audio_time_base
		? XRational{ audio_time_base->num, audio_time_base->den } : XRational{ 0, 1 };

	video_begin_pts_ = -1;
	audio_begin_pts_ = -1;
	got_key_ = false;
	written_ = 0;

	{
		// 清掉上一轮录制残留的包，否则会带着旧时间戳写进新文件
		std::unique_lock<std::mutex> lock(mux_);
		for (auto p : pkts_) av_packet_free(&p);
		pkts_.clear();
	}
	return true;
}

void XMuxTask::Do(AVPacket* pkt)
{
	if (!pkt || is_exit_) return;	// 已经停止就不再接收，避免队列无限增长

	// 1. 流索引映射：输入(解封装)索引 -> 输出(封装)索引
	//    不映射的话，写进封装器的 stream_index 可能是错的，
	//    av_interleaved_write_frame 会直接返回 EINVAL 把包丢掉
	if (video_dst_index_ >= 0 && pkt->stream_index == video_src_index_)
		pkt->stream_index = video_dst_index_;
	else if (audio_dst_index_ >= 0 && pkt->stream_index == audio_src_index_)
		pkt->stream_index = audio_dst_index_;
	else
		return;						// 不处理的流直接丢弃

	// 2. mp4 的首帧必须是关键帧，否则开头解不出来（黑屏）
	if (!got_key_)
	{
		if (!(pkt->flags & AV_PKT_FLAG_KEY)) return;
		got_key_ = true;
	}

	// 3. 引用计数 +1 后入队，主线程 av_packet_unref 之后数据仍然有效
	auto p = av_packet_alloc();
	if (!p) return;
	if (av_packet_ref(p, pkt) < 0)
	{
		av_packet_free(&p);
		return;
	}
	{
		std::unique_lock<std::mutex> lock(mux_);
		pkts_.push_back(p);
	}
	cv_.notify_one();
}
