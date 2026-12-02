#pragma once
#include "xtools.h"
#include "xdemux.h"
class XDemuxTask : public XThread
{
public:
	// 重载线程函数
	void Main() override;

	/// <summary>
	/// 打开解封装
	/// </summary>
	/// <param name="url">rtsp地址</param>
	/// <param name="timeout_ms">超时时间 单位(ms)</param>
	/// <returns></returns>
	bool Open(std::string url, int timeout_ms = 1000);

	/// <summary>
	/// 复制视频参数, 在 demux_ 成功打开
	/// 后调用直接复制视频参数
	/// </summary>
	/// <returns></returns>
	std::shared_ptr<XPara> CopyVideoPara() 
	{
		return demux_.CopyVideoPara();
	}

	std::shared_ptr<XPara> CopyAudioPara() 
	{
		return demux_.CopyAudioPara();
	}

	// 音视频在解封装中的流索引
	// 封装端的索引是按"先视频后音频"重新分配的，两边不一定一致，
	// 所以要把解封装这边的索引传给 XMuxTask 做映射
	int video_index() { return demux_.video_index(); }
	int audio_index() { return demux_.audio_index(); }

private:
	XDemux demux_;
	std::string url_;
	int timeout_ms_ = 0; // 超时时间
};
