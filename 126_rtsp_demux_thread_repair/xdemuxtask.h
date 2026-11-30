#pragma once
#include "xtools.h"
#include "xdemux.h"
class XDemuxTask : public XThread
{
public:
	// 派生类析构里先 Stop()，保证 demux_ 成员还活着时线程已退出
	~XDemuxTask() override;

	// 重载线程函数
	void Main() override;

	/// <summary>
	/// 打开解封装
	/// </summary>
	/// <param name="url">rtsp地址</param>
	/// <param name="timeout_ms">超时时间 单位(ms)</param>
	/// <returns></returns>
	bool Open(std::string url, int timeout_ms = 1000);
private:
	XDemux demux_;
};
