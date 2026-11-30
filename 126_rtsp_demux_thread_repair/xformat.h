#pragma once
#include <atomic>
#include <mutex>
#include "xtools.h"

// 前置声明
struct AVFormat;
struct AVFormatContext;
struct AVCodecParameters;
struct AVPacket;
struct AVCodecContext;

struct XRational { // 1:1 复刻 
	int num;	// Numerator
	int den;	// Denominator
};

void PrintErr(int err);
#define BERR(err) if (err!=0) {PrintErr(err);return 0;} // 返回0 false

/// <summary>
/// 封转和解封转的基类
/// </summary>
class XFormat
{
public:
	virtual ~XFormat();

	/// <summary>
	/// 复制参数，线程安全
	/// </summary>
	/// <param name="stream_index">对应c_streams 下标</param>
	/// <param name="dst">输出参数</param>
	/// <returns></returns>
	bool CopyPara(int stream_index, AVCodecParameters* dst);
	bool CopyPara(int stream_index, AVCodecContext* dst);

	/// <summary>
	/// 设置上下文，并且清理上次设置的值，如果传递NULL相当于
	/// 关闭上下文，线程安全
	/// </summary>
	/// <param name="c">全局上下文</param>
	void set_c(AVFormatContext* c);
	
	int audio_index() { return audio_index_; }
	int video_index() { return video_index_; }
	XRational video_time_base() { return video_time_base_; }
	XRational audio_time_base() { return audio_time_base_; }
	int video_codec_id() {	return video_codec_id_; }

	// 根据 timebase 换算时间
	bool RescaleTime(AVPacket* pkt, long long offset_pts, XRational time_base);
	
	// 设定超时时间
	void set_time_out_ms(int ms);

	// 判断是否超时：供 FFmpeg 的 interrupt_callback 调用。
	// 回调可能在持有 mux_ 的线程里同步触发，所以这里不能再去抢 mux_，
	// 用原子变量保证线程安全。
	inline bool IsTimeout() 
	{
		const int timeout = time_out_ms_.load(std::memory_order_relaxed);
		if (timeout <= 0)	// 未设置超时时，绝不能误判
			return false;

		const long long last = last_time_ms_.load(std::memory_order_relaxed);
		const long long now = NowMs();
		if (now - last > timeout)
		{
			last_time_ms_.store(now, std::memory_order_relaxed);
			return true;
		}
		return false;
	}
protected:
	// 给指定上下文挂中断回调；必须在 avformat_open_input 之前调用
	void AttachInterrupt(AVFormatContext* c);

	// 超时时间 毫秒（原子，避免与回调产生数据竞争）
	std::atomic<int> time_out_ms_{ 0 };
	// 上次接收到数据的时间
	std::atomic<long long> last_time_ms_{ 0 };

	AVFormatContext* c_ = nullptr;	// 封装解封装上下文
	std::mutex mux_;	// 针对c_上下文资源 互斥访问
	// video audio 在 stream 中的索引
	int audio_index_ = 1;	// 音频默认值1
	int video_index_ = 0;	// 视频默认值0
	XRational video_time_base_ = {1,25}; // 视频时间基数
	XRational audio_time_base_ = {1,9000}; // 音频时间基数
	int video_codec_id_ = 0;	// 视频编码器ID
};
