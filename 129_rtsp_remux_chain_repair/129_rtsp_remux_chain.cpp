#include <iostream>
#include <thread>
#include <chrono>
#include "xtools.h"
#include "xdemuxtask.h"
#include "xmuxtask.h"

#define LIVE "rtsp://10.132.136.202:8554/live"
#define LIVE_HEVC "rtsp://10.132.136.202:8554/live_hevc"
#define LIVE_AV1 "rtsp://10.132.136.202:8554/live_av1"

int main(int argc, char* argv[])
{
	XDemuxTask demux_task;
	while (!demux_task.Open(LIVE))
	{
		LOGERROR("demux_task.Open failed, retry...");
		MSleep(100);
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
	std::cout << "video_index=" << demux_task.video_index()
		<< " audio_index=" << demux_task.audio_index() << std::endl;

	XMuxTask mux_task;
	// 注意最后两个参数：解封装那边音视频的流索引
	// 封装端的索引是重新分配的（先视频后音频），必须做映射
	if (!mux_task.Open("rtsp_output1.mp4", video_para, video_time_base,
		audio_para, audio_time_base,
		demux_task.video_index(), demux_task.audio_index()))
	{
		LOGERROR("mux_task.Open failed!");
		return -1;
	}

	// 设定责任链：解封装 -> 封装
	demux_task.set_next(&mux_task);
	demux_task.Start();

	mux_task.Start();
	MSleep(5000); // 录制五秒视频
	mux_task.Stop(); // 会先把队列里的包写完再写 trailer

	if (!mux_task.Open("rtsp_output2.mp4", video_para, video_time_base,
		audio_para, audio_time_base,
		demux_task.video_index(), demux_task.audio_index()))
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
