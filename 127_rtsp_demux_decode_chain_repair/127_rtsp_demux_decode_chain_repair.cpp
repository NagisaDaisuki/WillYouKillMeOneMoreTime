#include <iostream>
#include <thread>
#include <chrono>
#include "xtools.h"
#include "xdemuxtask.h"
#include "xdecodetask.h"

// ============================================================================
// 127_rtsp_demux_decode_chain_repair
//
// 本工程是 128_rtsp_demux_decode_view 的"问题修复版"，代码逻辑保持原样，
// 只针对线程安全、断线重连、责任链三块做了修复，每处修改都在源码里用
// 【修复】/【问题】注释标出原因。
//
// main 里的改动：
//  1. 嵌套 if/else 在"打开成功"之后还会把同一个地址再 Open 一次，
//     等于丢掉一个可用连接重连 —— 改成简单的遍历
//  2. CopyVideoPara() 可能返回空指针，原代码直接 para->para 会崩 —— 加判空
//  3. 解码器不再硬编码视频流索引 0 —— 由解封装端提供
//  4. Stop 顺序反了：应先停生产者（解封装）再停消费者（解码）
//  5. 退出前解链，避免责任链上留下悬垂指针
// ============================================================================

#define LIVE "rtsp://10.132.136.202:8554/live"
#define LIVE_HEVC "rtsp://10.132.136.202:8554/live_hevc"
#define LIVE_AV1 "rtsp://10.132.136.202:8554/live_av1"

int main(int argc, char* argv[])
{
	const char* urls[] = { LIVE, LIVE_HEVC, LIVE_AV1 };

	XDemuxTask demux_task;

	// 【修复】原来的写法是：
	//     if (!Open(LIVE)) if (!Open(HEVC)) if (!Open(AV1)) return -1;
	//     else Open(AV1); else Open(HEVC); else Open(LIVE);
	// 打开成功之后又会在 else 分支里把同一个地址"再打开一次"，
	// 先前的连接被 set_c(nullptr) 关掉，等于白连一次（服务器端能看到两条会话）。
	// 这里改成顺序尝试，成功即停。
	bool opened = false;
	for (auto url : urls)
	{
		if (demux_task.Open(url))
		{
			opened = true;
			break;
		}
	}
	if (!opened)
	{
		LOGFATAL("main: 所有地址都打不开");
		return -1;
	}

	// 【修复】CopyVideoPara() 在"没有视频流"或"上下文未设置"时会返回空的
	// shared_ptr，原代码直接访问 para->para 就是空指针崩溃。
	// 注意：重连后参数可能变化，运行期由责任链的 OnParamChanged 事件处理。
	auto para = demux_task.CopyVideoPara();
	if (!para || !para->para)
	{
		LOGFATAL("main: 没有取到视频参数（该地址可能没有视频流）");
		return -1;
	}

	XDecodeTask decode_task;
	// 【修复】视频流索引由解封装端给出，解码器内部不再硬编码 0
	if (!decode_task.Open(para->para, demux_task.video_index()))
		return -1;

	// 解码器打开后，设定解封装的下一个责任链对象
	demux_task.set_next(&decode_task);

	demux_task.Start();
	decode_task.Start();

	getchar();

	// 【修复】停止顺序：先停生产者（解封装），再停消费者（解码）。
	// 原顺序是先停解码：解码线程退出后，解封装线程还在往队列里灌包，
	// 这些包没人消费，只能一路丢到队列上限再被丢弃。
	demux_task.Stop();
	// 【修复】解链：责任链用的是裸指针，不解链的话下游对象一旦先销毁就是悬垂指针
	demux_task.set_next(nullptr);
	decode_task.Stop();

	return EXIT_SUCCESS;
}
