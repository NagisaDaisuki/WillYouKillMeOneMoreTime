#include "xtools.h"
#include <sstream>
#include <chrono>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
}

#pragma comment(lib, "avcodec.lib")
#pragma comment(lib, "avformat.lib")

// 注意：睡眠和计时都必须用墙钟时间(steady_clock)
// 原来的 clock() 返回的是进程 CPU 时间（而且是所有线程累加的），
// 多线程下 "MSleep(5000) 录五秒" 和超时判断都不准
void MSleep(unsigned int ms) 
{
	std::this_thread::sleep_for(std::chrono::milliseconds(ms));
}

long long NowMs() 
{
	using namespace std::chrono;
	return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

void XFreeFrame(AVFrame** frame)
{
	if (!frame || !*frame) return;
	av_frame_free(frame);
	*frame = nullptr;
}

// 启动线程
void XThread::Start() 
{
	std::unique_lock<std::mutex> lock(m_);
	static int i = 0;
	i++;
	index_ = i;
	is_exit_ = false;
	// 启动线程
	th_ = std::thread(&XThread::Main, this);
	std::stringstream ss;
	ss << "XThread::Start(): " << index_ << "\n";
	LOGINFO(ss.str());
	// th_.detach();	// 子线程和主线程分离
}

// 停止线程（设置退出标志，等待线程退出）
void XThread::Stop() 
{
	std::stringstream ss;
	ss << "XThread::Stop() begin: " << index_ << "\n";
	
	LOGINFO(ss.str());

	is_exit_ = true;
	if (th_.joinable()) // 判断线程是否可以等待
		th_.join();		// 等待子线程退出
	
	ss.str("");
	ss << "XThread::Stop() end: " << index_ << "\n";
	LOGINFO(ss.str());
}

void XThread::Do(AVPacket* pkt)
{

}

void XThread::Next(AVPacket* pkt)
{
	std::unique_lock<std::mutex> lock(m_);
	if (next_)
		next_->Do(pkt); // 在这里调用责任链下一个操作的Do函数
}


XPara* XPara::Create()
{
	return new XPara();
}


XPara::XPara()
{
	para = avcodec_parameters_alloc();
	time_base = new AVRational();
}

XPara::~XPara() 
{
	if (para)
	{
		avcodec_parameters_free(&para);
	}
	if (time_base)
	{
		delete time_base;
		time_base = nullptr;
	}

}

AVPacket* XAVPacketList::Pop() 
{
	std::unique_lock<std::mutex> lock(mux_);
	if (pkts_.empty()) return nullptr;
	auto pkt = pkts_.front();
	pkts_.pop_front();
	return pkt;
}

void XAVPacketList::Push(AVPacket* pkt) 
{
	std::unique_lock<std::mutex> lock(mux_);
	// 生成新的 AVPacket 对象，引用计数+1
	auto p = av_packet_alloc();
	if (!p) return;
	if (av_packet_ref(p, pkt) < 0)
	{
		av_packet_free(&p);
		return;
	}
	pkts_.push_back(p);
	// 超出最大空间，清理数据，到关键帧位置
	// 将关键帧后一段 GOP全部清理 
	if (pkts_.size() > max_packets_) 
	{
		// 处理第一帧
		if (pkts_.front()->flags & AV_PKT_FLAG_KEY) // 关键帧
		{
			av_packet_free(&pkts_.front());
			pkts_.pop_front(); // 清理出队
			return;
		}
		// 清理所有非关键帧前的数据
		while (!pkts_.empty())
		{
			if (pkts_.front()->flags & AV_PKT_FLAG_KEY)
			{
				return;
			}
			av_packet_free(&pkts_.front());
			pkts_.pop_front(); // 清理出队
		}

	}
}
