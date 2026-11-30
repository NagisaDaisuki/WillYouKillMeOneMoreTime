#include <iostream>
#include <thread>
#include <chrono>
#include "xtools.h"
#include "xdemuxtask.h"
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
	XDemuxTask det;
	if (!det.Open(LIVE))
		if (!det.Open(LIVE_HEVC))
			if (!det.Open(LIVE_AV1))
				return -1;
			else
				det.Open(LIVE_AV1);
		else
			det.Open(LIVE_HEVC);
	else
		det.Open(LIVE);

	det.Start();
	getchar();
	det.Stop();
	return EXIT_SUCCESS;
}
