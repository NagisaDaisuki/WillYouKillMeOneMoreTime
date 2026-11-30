#pragma once
#include "xtools.h"
#include "xdemux.h"
class XDemuxTask : public XThread
{
public:
	// 重载线程函数
	void Main();

	/// <summary>
	/// 打开解封装
	/// </summary>
	/// <param name="url">rtsp地址</param>
	/// <param name="timeout_ms">超时时间 单位(ms)</param>
	/// <returns></returns>
	bool Open(std::string url, int timeout_ms = 1000);
private:
	XDemux demux_;
	std::string url_;
	int timeout_ms_ = 0; // 超时时间
};

