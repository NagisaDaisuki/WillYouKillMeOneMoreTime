#include <iostream>
#include <thread>
#include <chrono>
#include "xtools.h"
#include "xdemuxtask.h"

#define LIVE "rtsp://10.132.136.202:8554/live"
#define LIVE_HEVC "rtsp://10.132.136.202:8554/live_hevc"

int main(int argc, char* argv[])
{
	XDemuxTask det;
	if (!det.Open(LIVE_HEVC, 1000))
	{
		std::cerr << "open rtsp failed" << std::endl;
		return EXIT_FAILURE;
	}

	det.Start();

	// 按回车后主动停止并等待线程退出，避免栈对象析构时线程仍 joinable
	getchar();
	det.Stop();

	return EXIT_SUCCESS;
}
