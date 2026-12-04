#pragma once
#include <memory>		// std::shared_ptr<XPara>
#include <string>		// url_

#include "xtools.h"		// 直接基类 XThread
#include "xdemux.h"		// 成员 XDemux
class XDemuxTask : public XThread
{
public:
	// 【修复】派生类析构必须先 Stop()。
	// 基类 XThread 的析构函数执行时，派生类成员（demux_ 等）已经被销毁，
	// 这时候线程还在跑就会访问已释放对象。
	~XDemuxTask() override;

	// 重载线程函数
	void Main() override;

	/// <summary>
	/// 打开解封装
	/// </summary>
	/// <param name="url">rtsp地址</param>
	/// <param name="timeout_ms">读超时时间 单位(ms)；连接超时会在此基础上放宽</param>
	/// <returns></returns>
	bool Open(std::string url, int timeout_ms = 1000);

	/// 关闭连接（线程安全，内部会释放上下文并把 is_connected_ 置 false）
	void Close() { demux_.Close(); }

	/// <summary>
	/// 复制视频参数, 在 demux_ 成功打开
	/// 后调用直接复制视频参数
	/// </summary>
	/// <returns></returns>
	std::shared_ptr<XPara> CopyVideoPara() 
	{
		return demux_.CopyVideoPara();
	}

	/// 视频流索引（解码端用它过滤包，不要再硬编码 0）
	int video_index() { return demux_.video_index(); }

	bool is_connected() const { return demux_.is_connected(); }

private:
	/// 连接 + find_stream_info 的超时（读超时的 3 倍，最少 3 秒）
	int ConnectTimeoutMs() const;
	/// 分片等待，期间可被 Stop() 打断；返回 false 表示外部要求退出
	bool WaitExit(int ms);
	/// 断线后的重连流程（退避 + 上报新参数 + 广播重置）
	bool Reconnect(int& retry);

	XDemux demux_;
	std::string url_;
	int timeout_ms_ = 0; // 超时时间
};
