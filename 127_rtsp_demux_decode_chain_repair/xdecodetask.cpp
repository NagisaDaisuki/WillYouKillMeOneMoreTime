#include "xdecodetask.h"
#include <string>
extern "C" {
#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
}

#pragma comment(lib, "avformat.lib")
#pragma comment(lib, "avcodec.lib")


XDecodeTask::~XDecodeTask()
{
	// 【修复】必须在这里（派生类析构）停线程：
	// 基类析构执行时 decode_ / pkt_list_ / frame_ 都已经被销毁了
	Stop();

	// 清掉队列里没消费完的包，否则泄漏
	pkt_list_.Clear();
}

// 创建（或重建）解码器。调用者必须持有 mux_，
// 保证不会和本线程的 Send/Recv 同时操作同一个 AVCodecContext。
bool XDecodeTask::BuildCodec(AVCodecParameters* para)
{
	if (!para)
	{
		LOGERROR("XDecodeTask::BuildCodec: para is null!");
		return false;
	}

	auto c = XDecode::Create(para->codec_id, false);
	if (!c)
	{
		LOGERROR("XDecode::Create failed!");
		return false;
	}

	// 复制视频参数
	if (avcodec_parameters_to_context(c, para) < 0)
	{
		LOGERROR("avcodec_parameters_to_context failed!");
		avcodec_free_context(&c);
		return false;
	}

	decode_.set_c(c);	// set_c 内部会释放上一个上下文，所以重连后重建是安全的
	if (!decode_.Open())
	{
		LOGERROR("decode_.Open() failed!");
		return false;
	}

	LOGINFO("Open codec success!");
	return true;
}

bool XDecodeTask::Open(AVCodecParameters* para, int stream_index)
{
	if (!para)
	{
		LOGERROR("para is null!");
		return false; // 必须传递视频参数
	}

	std::unique_lock<std::mutex> lock(mux_);
	stream_index_ = stream_index;
	return BuildCodec(para);
}

// 责任链处理函数
// 【注意】这个函数运行在"解封装线程"里，只做入队，绝不能阻塞
void XDecodeTask::Do(AVPacket* pkt) 
{
	if (!pkt) return;

	// 【修复】不再硬编码 0：
	// 原来写 pkt->stream_index != 0，只要流的顺序不是"视频在第 0 路"，
	// 或者重连后流的索引变了，所有视频包都会被悄悄丢掉
	if (pkt->stream_index != stream_index_)
	{
		return;
	}

	pkt_list_.Push(pkt);
}

// 责任链"重置"事件：断流 / 重连 / 参数变更之后由上游广播下来
void XDecodeTask::OnReset()
{
	// 【修复】清掉断流前残留的包。它们属于上一段流，pts 已经断层，
	// 继续喂给解码器只会花屏，而且要很久才能追上新流
	pkt_list_.Clear();

	std::unique_lock<std::mutex> lock(mux_);
	// 【修复】请求 flush：真正的 avcodec_flush_buffers 交给解码线程执行，
	// 这样不会和它的 Send/Recv 抢解码器上下文
	need_flush_ = true;

	LOGINFO("XDecodeTask::OnReset: 已清空队列，等待解码线程 flush");
}

// 责任链"参数变更"事件
void XDecodeTask::OnParamChanged(XPara* para)
{
	if (!para || !para->para) return;

	pkt_list_.Clear();

	std::unique_lock<std::mutex> lock(mux_);

	// 深拷贝一份参数：para 是上游的临时对象，返回后就不保证有效了
	if (!pending_para_)
		pending_para_.reset(XPara::Create());
	avcodec_parameters_copy(pending_para_->para, para->para);
	if (para->time_base && pending_para_->time_base)
		*pending_para_->time_base = *para->time_base;

	// 【修复】重连后如果分辨率/编码档位变了，旧的 AVCodecContext 是解不了新流的，
	// 必须重建。置标志，由解码线程自己重建。
	need_reopen_ = true;

	LOGINFO("XDecodeTask::OnParamChanged: 收到新参数，等待重建解码器");
}

void XDecodeTask::ApplyPending()
{
	std::unique_lock<std::mutex> lock(mux_);

	if (need_reopen_)
	{
		need_reopen_ = false;
		need_flush_ = false;	// 重建本身就等价于清空缓冲

		if (pending_para_)
		{
			LOGINFO("XDecodeTask: 视频参数变更，重建解码器");
			if (!BuildCodec(pending_para_->para))
				LOGERROR("XDecodeTask: 重建解码器失败");
			pending_para_.reset();
		}
		return;
	}

	if (need_flush_)
	{
		need_flush_ = false;
		// 【修复】关键：不清 avcodec 内部缓冲，重连后它会继续吐旧帧、
		// 或者因为参考帧缺失疯狂报错
		decode_.Flush();
	}
}

int XDecodeTask::DrainFrames()
{
	int n = 0;
	while (!is_exit_)
	{
		std::unique_lock<std::mutex> lock(mux_);
		if (!frame_) break;
		if (!decode_.Recv(frame_)) break;	// 没有更多帧了（含 EAGAIN）

		++n;
		// TODO: 解码后的 frame 应该继续沿责任链往下走（送显 / 编码 / 推流），
		//       这里先只统计数量
		std::cout << "@" << std::flush;
	}
	return n;
}

// 线程主函数
void XDecodeTask::Main() 
{
	{
		std::unique_lock<std::mutex> lock(mux_);
		if (!frame_) // frame没有被申请
		{
			frame_ = av_frame_alloc();
		}
		if (!frame_)
		{
			LOGFATAL("XDecodeTask: av_frame_alloc failed");
			return;
		}
	}

	while (!is_exit_) 
	{
		// 先处理上游投递过来的"重建 / flush"请求
		ApplyPending();

		// 【修复】条件变量等待，最多阻塞 20ms；
		// 原实现是 Pop 立即返回 nullptr + 自己 sleep(1ms) 轮询
		AVPacket* pkt = pkt_list_.Pop(20);
		if (!pkt) 
		{
			continue;
		}

		// 【修复】EAGAIN 不能丢包：
		// 解码器内部缓冲满时 Send 返回 EAGAIN，正确做法是先把帧取走腾出空间，
		// 再重发同一包。原来直接 av_packet_free 掉，等于随机丢帧。
		for (int i = 0; i < 16 && !is_exit_; ++i)
		{
			int re = decode_.Send(pkt);
			if (re == XCODEC_AGAIN)
			{
				if (DrainFrames() == 0)
					break;	// 一帧都取不出来，说明真的卡住了，放弃这一包避免死循环
				continue;	// 腾出空间后重发
			}
			break;
		}

		av_packet_free(&pkt); // 后面使用智能指针自动释放

		// 【修复】每个包之后都把内部缓冲抽干。
		// 原实现一个包只 Recv 一次：一个包解出多帧时，多出来的帧会积压在
		// 解码器内部，表现为画面延迟越来越大，最后 Send 一直 EAGAIN。
		DrainFrames();
	}

	{
		std::unique_lock<std::mutex> lock(mux_);
		if (frame_)
			av_frame_free(&frame_); // 线程结束时释放 frame
	}
}
