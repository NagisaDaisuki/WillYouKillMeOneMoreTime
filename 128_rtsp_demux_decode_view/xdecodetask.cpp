#include "xdecodetask.h"
extern "C" {
#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
}

#pragma comment(lib, "avformat.lib")
#pragma comment(lib, "avcodec.lib")


bool XDecodeTask::Open(AVCodecParameters* para)
{
	if (!para)
	{
		LOGERROR("para is null!");
		return false; // 必须传递视频参数
	}
	std::unique_lock<std::mutex> lock(mux_);
	
	auto c = XDecode::Create(para->codec_id, false);
	if (!c) 
	{
		LOGERROR("XDecode::Create failed!");
		return false;
	}

	// 复制视频参数
	avcodec_parameters_to_context(c, para);
	decode_.set_c(c);
	if (!decode_.Open()) 
	{
		LOGERROR("decode_.Open() failed!");
		return false;
	}
	LOGINFO("Open codec success!")
	return true;
}

// 责任链处理函数
void XDecodeTask::Do(AVPacket* pkt) 
{
	std::cout << "#" << std::flush;
	
	// 视频流
	if (!pkt || pkt->stream_index != 0) // 判断是否是视频
	{
		return;
	}
	pkt_list_.Push(pkt);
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
	}

	while (!is_exit_) 
	{
		AVPacket* pkt = pkt_list_.Pop();
		if (!pkt) 
		{
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
			continue;
		}
		// 发送到解码线程，存到内部缓冲区
		// 只能从内部缓冲区取 AVFrame，不能直接从外部传入 AVFrame
		bool re = decode_.Send(pkt);
		av_packet_free(&pkt); // 后面使用智能指针自动释放
		if (!re) 
		{
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
			continue;
		}
		
		{
			// 在接收 AVFrame 时加锁，
			// 避免在解码线程中释放 frame 导致崩溃
			std::unique_lock<std::mutex> lock(mux_);
			if (decode_.Recv(frame_))
			{
				std::cout << "@" << std::flush;
				need_view_ = true; // 需要渲染
			}
		}
		// 不让 CPU 把一个线程资源耗尽
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}

	{
		std::unique_lock<std::mutex> lock(mux_);
		if (frame_)
			av_frame_free(&frame_); // 线程结束时释放 frame
	}
}

AVFrame* XDecodeTask::GetFrame()
{
   std::unique_lock<std::mutex> lock(mux_);
   if (!need_view_ || !frame_ || !frame_->buf[0]) return nullptr;
   auto f = av_frame_alloc();
   auto re = av_frame_ref(f, frame_); // 引用计数加一
   if (re != 0)
   {
	   av_frame_free(&f);
	   PrintErr(re);
	   return nullptr;
   }
   need_view_ = false; // 只渲染一次
   return f;
}
