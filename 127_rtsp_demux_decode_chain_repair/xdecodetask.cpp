#include "xdecodetask.h"
#include <string>
extern "C" {
#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
}



XDecodeTask::~XDecodeTask()
{
	// 【修复�必须在这里（派生类析构）停线程�
	// 基类析构执�时 decode_ / pkt_list_ / frame_ 都已经��毁了
	Stop();

	// 清掉队列里没消费完的包，否则泄漏
	pkt_list_.Clear();
}

// 创建（或重建）解码器。调用�必须持� mux_�
// 保证不会和本线程� Send/Recv 同时操作同一� AVCodecContext�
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

	// 复制视�参�
	if (avcodec_parameters_to_context(c, para) < 0)
	{
		LOGERROR("avcodec_parameters_to_context failed!");
		avcodec_free_context(&c);
		return false;
	}

	decode_.set_c(c);	// set_c 内部会释放上��上下文，�以重连后重建�安全�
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
		return false; // 必须传���参�
	}

	std::unique_lock<std::mutex> lock(mux_);
	stream_index_ = stream_index;
	return BuildCodec(para);
}

// 责任链�理函数
// 【注意�这�函数运�在"解封装线�"里，�做入队，绝不能阻�
void XDecodeTask::Do(AVPacket* pkt) 
{
	if (!pkt) return;

	// 【修复�不再硬编码 0�
	// 原来� pkt->stream_index != 0，只要流的顺序不�"视�在� 0 �"�
	// 或�重连后流的索引变了，所有��包都会�悄悄丢掉
	if (pkt->stream_index != stream_index_)
	{
		return;
	}

	pkt_list_.Push(pkt);
}

// 责任�"重置"事件：断� / 重连 / 参数变更之后由上游广�下来
void XDecodeTask::OnReset()
{
	// 【修复�清掉断流前残留的包。它�属于上一段流，pts 已经�层，
	// 继续喂给解码器只会花屏，而且要很久才能追上新�
	pkt_list_.Clear();

	std::unique_lock<std::mutex> lock(mux_);
	// 【修复��求 flush：真正的 avcodec_flush_buffers 交给解码线程执�，
	// 这样不会和它� Send/Recv 抢解码器上下�
	need_flush_ = true;

	LOGINFO("XDecodeTask::OnReset: 已清空队列，等待解码线程 flush");
}

// 责任�"参数变更"事件
void XDecodeTask::OnParamChanged(XPara* para)
{
	if (!para || !para->para) return;

	pkt_list_.Clear();

	std::unique_lock<std::mutex> lock(mux_);

	// 深拷贝一份参数：para �上游的临时�象，返回后就不保证有效�
	if (!pending_para_)
		pending_para_.reset(XPara::Create());
	avcodec_parameters_copy(pending_para_->para, para->para);
	if (para->time_base && pending_para_->time_base)
		*pending_para_->time_base = *para->time_base;

	// 【修复�重连后如果分辨�/编码档位变了，旧� AVCodecContext �解不了新流的�
	// 必须重建。置标志，由解码线程�己重建�
	need_reopen_ = true;

	LOGINFO("XDecodeTask::OnParamChanged: 收到新参数，等待重建解码�");
}

void XDecodeTask::ApplyPending()
{
	std::unique_lock<std::mutex> lock(mux_);

	if (need_reopen_)
	{
		need_reopen_ = false;
		need_flush_ = false;	// 重建��就等价于清空缓冲

		if (pending_para_)
		{
			LOGINFO("XDecodeTask: 视�参数变更，重建解码�");
			if (!BuildCodec(pending_para_->para))
				LOGERROR("XDecodeTask: 重建解码器失�");
			pending_para_.reset();
		}
		return;
	}

	if (need_flush_)
	{
		need_flush_ = false;
		// 【修复�关�：不� avcodec 内部缓冲，重连后它会继续吐旧帧�
		// 或�因为参考帧缺失�狂报�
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
		if (!decode_.Recv(frame_)) break;	// 没有更�帧了（� EAGAIN�

		++n;
		// TODO: 解码后的 frame 应�继�沿责任链�下走（�显 / 编码 / 推流），
		//       这里先只统�数�
		std::cout << "@" << std::flush;
	}
	return n;
}

// 线程主函�
void XDecodeTask::Main() 
{
	{
		std::unique_lock<std::mutex> lock(mux_);
		if (!frame_) // frame没有�申�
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
		// 先�理上游投�过来的"重建 / flush"请求
		ApplyPending();

		// 【修复�条件变量等待，�多阻� 20ms�
		// 原实现是 Pop 立即返回 nullptr + �� sleep(1ms) ��
		AVPacket* pkt = pkt_list_.Pop(20);
		if (!pkt) 
		{
			continue;
		}

		// 【修复�EAGAIN 不能丢包�
		// 解码器内部缓冲满� Send 返回 EAGAIN，�确做法�先把帧取走腾出空间，
		// 再重发同�包�原来直� av_packet_free 掉，等于随机丢帧�
		for (int i = 0; i < 16 && !is_exit_; ++i)
		{
			int re = decode_.Send(pkt);
			if (re == XCODEC_AGAIN)
			{
				if (DrainFrames() == 0)
					break;	// �帧都取不出来，�明真的卡住了，放弃这一包避免�循�
				continue;	// 腾出空间后重�
			}
			break;
		}

		av_packet_free(&pkt); // 后面使用智能指针�动释�

		// 【修复�每�包之后都把内部缓冲抽干�
		// 原实现一�包只 Recv �次：��包解出�帧时，多出来的帧会�压在
		// 解码器内�，表现为画面延迟越来越大，最� Send �� EAGAIN�
		DrainFrames();
	}

	{
		std::unique_lock<std::mutex> lock(mux_);
		if (frame_)
			av_frame_free(&frame_); // 线程结束时释� frame
	}
}
