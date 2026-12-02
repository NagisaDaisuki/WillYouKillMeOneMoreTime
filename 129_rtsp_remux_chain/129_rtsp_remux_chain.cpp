#include <iostream>
#include <thread>
#include <chrono>
#include "xtools.h"
#include "xdemuxtask.h"
#include "xdecodetask.h"
#include "xvideoview.h"
#include "xmuxtask.h"

#define LIVE "rtsp://10.132.136.202:8554/live"
#define LIVE_HEVC "rtsp://10.132.136.202:8554/live_hevc"
#define LIVE_AV1 "rtsp://10.132.136.202:8554/live_av1"

int main(int argc, char* argv[])
{
	XDemuxTask demux_task;
	for (;;)
	{
		if (demux_task.Open(LIVE))
		{
			break;
		}
		MSleep(100);
		continue;
	}
	
	auto vpara = demux_task.CopyVideoPara();
	AVCodecParameters* video_para = nullptr;
    AVCodecParameters* audio_para = nullptr;
    AVRational* video_time_base = nullptr;
    AVRational* audio_time_base = nullptr;
    if (vpara)
    {
        video_para = vpara->para;
        video_time_base = vpara->time_base;
    }
    auto apara = demux_task.CopyAudioPara();
    if (apara)
    {
        audio_para = apara->para;
        audio_time_base = apara->time_base;
    }
    XMuxTask mux_task;
    if (!mux_task.Open("rtsp_output1.mp4", video_para, video_time_base,
        audio_para, audio_time_base
    ))
    {
        LOGERROR("mux_task.Open failed!");
        return -1;
    }

	// 解码器打开后，设定解封装的下一个责任链对象
	demux_task.set_next(&mux_task);
	demux_task.Start();
	
	mux_task.Start();
	MSleep(5000); // 录制五秒视频
	mux_task.Stop();

	if (!mux_task.Open("rtsp_output2.mp4", video_para, video_time_base,
		audio_para, audio_time_base)) // 可能没有音频参数设置 nullptr
	{
		LOGERROR("mux_task.Open failed");
		return -1;
	}

	mux_task.Start();
	MSleep(5000); // 录制五秒视频
	mux_task.Stop();

	getchar();
	demux_task.Stop();
	return EXIT_SUCCESS;
}
