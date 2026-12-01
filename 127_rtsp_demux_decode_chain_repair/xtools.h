#pragma once
#include <thread>
#include <iostream>
#include <mutex>
#include <condition_variable>
#include <atomic>
#include <chrono>
#include <string>
#include <list>

// 前置声明
struct AVPacket;
struct AVCodecParameters;
struct AVRational;
class XPara;

// ============================================================================
// 【本文件的问题与修复总览】
//  1. is_exit_ 是非原子的 bool，主线程写、工作线程读 → 数据竞争(C++ 未定义行为)
//  2. 一把 m_ 同时保护 th_ / is_exit_ / next_ 三件事 → 职责耦合，
//     Start() 持锁建线程、Next() 持锁调下游，互相阻塞
//  3. Next() 在持锁状态下调用下游 Do() → 锁持有范围过大，
//     且 std::mutex 不可重入，责任链一旦回环就自死锁
//  4. XThread 没有虚析构函数 → 通过基类指针 delete 是未定义行为
//  5. XAVPacketList 没有 Clear()，线程退出时残留的包泄漏；
//     没有条件变量，消费端只能 1ms 轮询；GOP 丢弃策略与注释不符
//  6. 责任链只能传 AVPacket，无法传递"断流/重连/参数变更"这类事件
// ============================================================================

// 日志级别 DEBUG INFO ERROR FATAL
enum XLogLevel
{
	XLOG_TYPE_DEBUG,
	XLOG_TYPE_INFO,
	XLOG_TYPE_ERROR,
	XLOG_TYPE_FATAL,
};
#define LOG_MIN_LEVEL XLOG_TYPE_DEBUG

// 【修复-日志】原宏直接 std::cout << a << b << c，多线程打印时会互相穿插
// （"-" "." "#" "@" 几个线程同时刷屏）。这里改成一次拼好、并用互斥量串行输出。
inline void XLogPrint(int level, const char* file, int line, const std::string& s)
{
	static std::mutex log_mux;	// C++11 起静态局部变量的初始化本身是线程安全的
	std::unique_lock<std::mutex> lock(log_mux);
	std::cout << level << ":" << file << ":" << line << ":\n" << s << std::endl;
}
#define XLOG(s,level) \
		if (level>=LOG_MIN_LEVEL) \
		XLogPrint(level,__FILE__,__LINE__,(s))
#define LOGDEBUG(s) XLOG(s,XLOG_TYPE_DEBUG)
#define LOGINFO(s) XLOG(s,XLOG_TYPE_INFO)
#define LOGERROR(s) XLOG(s,XLOG_TYPE_ERROR)
#define LOGFATAL(s) XLOG(s,XLOG_TYPE_FATAL)

// 自定义睡眠函数
void MSleep(unsigned int ms);

// 获取当前时间函数（毫秒，单调递增，用于超时判断）
long long NowMs();

// ============================================================================
// 线程基类 + 责任链节点
//
// 设计要点（也是这次修复的核心）：
//   · is_exit_ 用 std::atomic<bool>：跨线程可见，不需要 volatile、不需要加锁
//   · 生命周期用 life_m_，责任链指针用 std::atomic<XThread*>：两件事分开
//   · Next() 只取一次下游快照，出锁之后再调 Do()：下游再慢也不占着上游的锁
//   · 新增 OnReset() / OnParamChanged() 两条"事件"通道，
//     解决"责任链只能传 AVPacket、传不了断流/参数变更"的问题
// ============================================================================
class XThread {
public:
	/// <summary>
	/// 启动线程接口（重复调用会被忽略，不会 terminate）
	/// </summary>
	virtual void Start();

	/// <summary>
	/// 停止线程接口（设置退出标志，等待线程退出）
	/// 直接终止线程会导致数据丢失，比如视频录制尾部 moov
	/// 写入失败导致视频文件失效
	/// </summary>
	virtual void Stop();

	// 【修复】加虚析构函数。
	// 原实现没有虚析构：通过 XThread* 删除派生类对象是未定义行为，
	// 派生类析构不会执行（资源泄漏）。
	// 注意：派生类必须在自己析构函数里先调用 Stop()，
	// 因为基类析构执行时派生类成员已经销毁，此时线程还在跑就会访问已释放内存。
	virtual ~XThread();

	/// <summary>
	/// 执行任务函数，需要重载（线程安全）
	/// </summary>
	virtual void Do(AVPacket* pkt);

	/// <summary>
	/// 传递参数到下一个责任链函数（线程安全）
	/// </summary>
	virtual void Next(AVPacket* pkt);

	// ------------------------------------------------------------------
	// 【新增】责任链上的"事件"通道
	//
	// 原设计里责任链只能传 AVPacket，所以"流断了""重连后参数变了"这类
	// 控制信息根本传不下去，解码端也就无法 flush / 重建解码器 —— 这是
	// 重连后花屏、报错的根本原因。
	// 现在补两条事件：OnReset（重置）和 OnParamChanged（参数变更），
	// 基类默认实现就是把事件继续往链下转发。
	// ------------------------------------------------------------------
	virtual void OnReset();
	virtual void OnParamChanged(XPara* para);

	/// 沿责任链向下广播"重置"事件（断流/重连/seek 之后调用）
	void NextReset();
	/// 沿责任链向下广播"参数变更"事件
	void NextParam(XPara* para);

	/// 设置责任链下一个节点（线程安全）
	void set_next(XThread* xt)
	{
		// 【修复】用原子指针发布，读路径完全无锁；
		// 原来的写法要拿 m_，会和 Next() 抢同一把锁。
		next_.store(xt, std::memory_order_release);
	}

	/// 取当前下游节点（线程安全）
	XThread* next() const { return next_.load(std::memory_order_acquire); }

	bool is_exit() const { return is_exit_.load(std::memory_order_acquire); }

protected:
	/// <summary>
	/// 线程入口函数
	/// 纯虚函数 要求继承者必须重载
	/// 不重载就为抽象类不能实例化对象
	/// XThread 本身为抽象类
	/// </summary>
	virtual void Main() = 0;

	// 标志线程退出
	// 【修复】必须是 atomic：主线程 Stop() 写、工作线程 Main() 读，
	// 普通 bool 在这里是数据竞争。MSVC 调试版碰巧能跑，
	// 一旦开启优化，循环条件可能被提升进寄存器，Stop() 就永远停不下线程。
	std::atomic<bool> is_exit_{ false };

	// 线程索引号（只在 Start/Stop 里、持 life_m_ 时读写）
	int index_ = 0;

private:
	std::thread th_;
	// 【修复】把原来的 m_ 拆开：
	//   life_m_ 只保护 th_ 和 Start/Stop 的互斥
	//   next_    改用原子指针，不再需要锁
	// 原实现让 Start()（持锁建线程）和 Next()（持锁调下游）争同一把锁，
	// 结果是"主线程想换责任链节点"会被"解封装线程发一个包"卡住。
	std::mutex life_m_;

	// 责任链下一个节点
	// 【修复】用原子指针，避免"持锁调用下游"这个最要命的写法
	std::atomic<XThread*> next_{ nullptr };
};


// 音视频参数
class XPara
{
public:
	AVCodecParameters* para = nullptr; // 音视频参数
	AVRational* time_base = nullptr; // 时间基数
	// 创建对象
	static XPara* Create();
	~XPara();
private:
	// 私有禁止创建栈中对象
	XPara();
};


/// <summary>
/// 线程安全 AVPacketList
/// 在 DecodeTask 中使用，
/// 在责任链处理函数 XDecodeTask::Do 中
/// 先把 AVPacket 放入 XAVPacketList 中，
/// 线程函数再从 XAVPacketList 中取出 AVPacket 进行解码
/// 避免多线程同时访问 XAVPacketList 导致崩溃
/// </summary>
class XAVPacketList
{
public:
	// 【修复】析构时清空队列，否则线程退出时残留的包（最多 100 个）直接泄漏
	~XAVPacketList();

	/// <summary>
	/// 取出一包。队列空时最多等待 timeout_ms 毫秒后返回 nullptr。
	/// 【修复】改用条件变量等待，替代原来"消费者自己 sleep(1ms) 轮询"的做法，
	/// 既省 CPU，也让 Stop() 的响应延迟可控。
	/// 返回的 AVPacket 由 List 自己分配，调用者负责 av_packet_free。
	/// </summary>
	AVPacket* Pop(int timeout_ms = 20);

	/// <summary>
	/// 放入一包（内部 av_packet_ref，调用者的 pkt 可以立刻 unref）
	/// 返回 false 表示分配/引用失败。
	/// </summary>
	bool Push(AVPacket* pkt);

	/// 清空队列（断流重连、线程退出时调用），线程安全
	void Clear();

	size_t size();
	size_t dropped();

private:
	/// 丢弃一个完整 GOP，避免把"没有参考帧"的残包喂给解码器（调用者需持 mux_）
	void DropOneGop();

	std::list<AVPacket*> pkts_; // 队列：尾插头出
	size_t max_packets_ = 100; // 最大列表数量
	size_t dropped_ = 0;        // 累计丢包数，便于观察抓不到关键帧的情况
	std::mutex mux_; // 互斥锁
	std::condition_variable cv_; // 【新增】有数据/被清空时唤醒等待者
};

class XTools
{
};
