#include <iostream>
#include <thread>
#include <chrono>
#include "xtools.h"
#include "xdemuxtask.h"
#include "xdecodetask.h"
#include "xvideoview.h"
//class TestThread : public XThread {
//public:
//	void Main()
//	{
//		LOGDEBUG("TestThread Main begin")
//		while (!is_exit_) 
//		{
//			std::this_thread::sleep_for(std::chrono::milliseconds(1));
//		}
//		LOGDEBUG("TestThread Main end")
//	}
//};

#define LIVE "rtsp://10.132.136.202:8554/live"
#define LIVE_HEVC "rtsp://10.132.136.202:8554/live_hevc"
#define LIVE_AV1 "rtsp://10.132.136.202:8554/live_av1"

int main(int argc, char* argv[])
{
	
	/*TestThread tt;
	tt.Start();
	std::this_thread::sleep_for(std::chrono::seconds(3));
	tt.Stop();*/
	XDemuxTask demux_task;
	/*if (!demux_task.Open(LIVE))
		if (!demux_task.Open(LIVE_HEVC))
			if (!demux_task.Open(LIVE_AV1))
				return -1;
			else
				demux_task.Open(LIVE_AV1);
		else
			demux_task.Open(LIVE_HEVC);
	else
		demux_task.Open(LIVE);*/
	demux_task.Open(LIVE_HEVC);
	
	auto para = demux_task.CopyVideoPara();

	/// 初始化渲染
	auto view = XVideoView::Create();
	view->Init(para->para);


	XDecodeTask decode_task;
	if (!decode_task.Open(para->para))
		return -1;
	// 解码器打开后，设定解封装的下一个责任链对象
	demux_task.set_next(&decode_task);

	demux_task.Start();
	decode_task.Start();

	for (;;)
	{
		auto f = decode_task.GetFrame();
		if (!f)
		{
			MSleep(1);
			continue;
		}
		view->DrawFrame(f);
		XFreeFrame(&f);
	}

	getchar();
	decode_task.Stop();
	demux_task.Stop();
	return EXIT_SUCCESS;
}
