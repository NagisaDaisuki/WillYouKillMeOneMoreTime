#pragma once

// 【依赖】只 include 本文件自己用到的东西：
//   · <memory>  —— CopyVideoPara() 返回 std::shared_ptr<XPara>（之前缺的就是这一行）
//   · <mutex>   —— mux_
//   · <atomic>  —— time_out_ms_ / is_connected_ 等跨线程标志
//   · "xtools.h" —— XPara、PrintErr、日志、NowMs 这些工具设施
//   AVFormatContext / AVCodecParameters / AVCodecContext 由 xtools.h 带出的
//   xffmpeg_fwd.h 提供前置声明，本文件不需要 include 任何 FFmpeg 头。
#include <atomic>
#include <memory>
#include <mutex>

#include "xtools.h"

// 【注意】这个结构体只是 AVRational 的 1:1 复刻（{num, den}），
// 之所以不直接用 AVRational，是为了让头文件不必 include libavutil/rational.h，
// 保持"头文件零 FFmpeg 依赖"这条规则。两者内存布局一致，可以安全赋值。
struct XRational { // 1:1 复刻 
	int num;	// Numerator
	int den;	// Denominator
};

/// <summary>
/// 封转和解封转的基类
///
/// 【本文件的问题与修复】
///  1. is_connected_ / last_time_ms_ / time_out_ms_ 这三个"跨线程可见的标志"
///     原来是普通成员：解封装线程写、超时回调写、别的线程可能读，全是数据竞争
///     → 改成 std::atomic，语义和开销都正确
///  2. CopyVideoPara() 在加锁之前就读了 video_index_，等于锁了个寂寞 → 移到锁内
///  3. set_c(c) 没有"同一个上下文"的判断，重复设置会把刚打开的上下文关掉 → 加判断
///  4. 超时回调是在 av_read_frame / avformat_open_input 内部被调用的，
///     此时调用方正持着 mux_ —— 回调里绝对不能去拿 mux_，否则自死锁（加注释约定）
/// </summary>
class XFormat
{
public:
	/// <summary>
	/// 复制参数，线程安全
	/// </summary>
	/// <param name="stream_index">对应c_streams 下标</param>
	/// <param name="dst">输出参数</param>
	/// <returns>是否成功</returns>
	bool CopyPara(int stream_index, AVCodecParameters* dst);
	bool CopyPara(int stream_index, AVCodecContext* dst);
	
	// 返回智能指针，复制视频参数
	std::shared_ptr<XPara> CopyVideoPara();

	/// <summary>
	/// 设置上下文，并且清理上次设置的值，如果传递NULL相当于
	/// 关闭上下文，线程安全
	/// </summary>
	/// <param name="c">全局上下文</param>
	void set_c(AVFormatContext* c);

	/// 关闭并释放上下文（等价于 set_c(nullptr)，语义更清楚）
	void Close() { set_c(nullptr); }
	
	int audio_index() { return audio_index_; }
	int video_index() { return video_index_; }
	XRational video_time_base() { return video_time_base_; }
	XRational audio_time_base() { return audio_time_base_; }
	int video_codec_id() {	return video_codec_id_; }

	// 根据 timebase 换算时间
	bool RescaleTime(AVPacket* pkt, long long offset_pts, XRational time_base);
	
	// 设定超时时间
	void set_time_out_ms(int ms);

	// 重置超时计时起点（打开连接 / 重连成功后调用）
	void ResetTimeout() { last_time_ms_ = NowMs(); }

	/// <summary>
	/// 绑定"外部要求退出"的标志（通常是 XThread::is_exit_）
	/// 【新增】原来 Stop() 只能置标志后干等 join，
	/// 而线程可能正阻塞在 av_read_frame 里，只有超时到了才醒 ——
	/// 一次 Stop 要等一个完整的读超时。
	/// 绑定之后，退出请求可以直接从中断回调里打断阻塞的 I/O。
	/// 必须在开始读取之前调用（不要在读取过程中反复改绑）。
	/// </summary>
	void BindAbortFlag(std::atomic<bool>* flag) { abort_flag_ = flag; }

	// 判断是否超时
	// 【重要约定】本函数会被 FFmpeg 以中断回调的形式在 av_read_frame /
	// avformat_open_input 内部调用，此时调用方正持有 mux_。
	// 所以本函数（以及它调用的所有东西）绝对不能去拿 mux_，否则必死锁。
	bool IsTimeout() 
	{
		// 外部要求退出：立刻中断，让阻塞中的 I/O 返回，Stop() 不用干等超时
		if (abort_flag_ && abort_flag_->load(std::memory_order_relaxed))
			return true;

		const int to = time_out_ms_.load(std::memory_order_relaxed);
		if (to <= 0) return false;	// 没设超时就不判断

		const long long now = NowMs();
		const long long last = last_time_ms_.load(std::memory_order_relaxed);
		if (now - last > to) // 超时
		{
			last_time_ms_ = now; // 不是一直超时
			// 如果超时就认为连接断开
			is_connected_ = false;
			return true;
		}
		return false;
	}

	// 判断是否连接成功
	// 【修复】读 atomic，原来是裸 bool
	bool is_connected() const { return is_connected_.load(std::memory_order_acquire); }

protected:
	// 给指定上下文安装超时中断回调
	void ApplyInterrupt(AVFormatContext* c);

	// 【修复】三个跨线程标志全部改成原子量。
	// atomic<int>/atomic<long long>/atomic<bool> 与原有用法完全兼容（可直接赋值/参与运算），
	// 所以 set_c、IsTimeout 内部代码几乎不用改。
	std::atomic<int> time_out_ms_{ 0 };			// 超时时间 毫秒
	std::atomic<long long> last_time_ms_{ 0 };	// 上次接收到数据的时间
	std::atomic<bool> is_connected_{ false };	// 是否连接成功 用于判断断开重连
	std::atomic<bool>* abort_flag_ = nullptr;	// 外部退出标志（可为空）

	AVFormatContext* c_ = nullptr;	// 封装解封装上下文
	std::mutex mux_;	// 针对c_上下文资源 互斥访问
	// video audio 在 stream 中的索引
	int audio_index_ = 1;	// 音频默认值1
	int video_index_ = 0;	// 视频默认值0
	XRational video_time_base_ = {1,25}; // 视频时间基数
	XRational audio_time_base_ = {1,9000}; // 音频时间基数
	int video_codec_id_ = 0;	// 视频编码器ID
};
