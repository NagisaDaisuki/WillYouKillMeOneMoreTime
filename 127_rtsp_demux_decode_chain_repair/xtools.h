#pragma once

// ============================================================================
//  xtools.h —— 全工程唯一的「公共依赖入口」
//
//  【为什么要有这个文件】
//  之前每个头文件各自 include 一部分标准库、各自前置声明一部分 FFmpeg 类型，
//  结果是：谁少写一行，就在谁那里炸，而且 MSVC 的报错极具误导性。
//  典型现象：xformat.h 用了 std::shared_ptr 却没 include <memory>，
//  编译器在解析 XFormat 类体时出错，错误恢复机制把后面的类"塞进"了
//  XAVPacketList 里面，于是满屏都是
//        C2039 "CopyVideoPara": 不是 "XAVPacketList::XFormat" 的成员
//        C2039 "Create": 不是 "XAVPacketList::XCodec" 的成员
//  349 个错误其实只有一个根因。所以这里把所有公共依赖一次性收口。
//
//  【本工程的 include 规则】（改代码时请遵守，否则还会出同样的问题）
//    1. 需要标准库 / FFmpeg 类型 / 日志 / 工具函数 / XThread / XPara /
//       XAVPacketList —— 只写 #include "xtools.h"，不要再单独 include 标准库。
//    2. 头文件里【不要】include FFmpeg 的头文件，只用下面的前置声明。
//       只有 .cpp 才 include <libavformat/avformat.h> 等（需要 extern "C"）。
//       例外：xsws.h / xsdl.h 需要完整类型（SwsContext、SDL_*），单独说明。
//    3. 派生类头文件只 include 自己的直接基类头（基类头已经带上了 xtools.h），
//       不要为了"顺手"把整条链都 include 进来，避免循环包含。
//
//  【依赖拓扑】（箭头 = include）
//      xtools.h  ←── 所有文件
//        ├── xformat.h ──> xdemux.h ──> xdemuxtask.h
//        │            └──> xmux.h
//        ├── xcodec.h  ──> xdecode.h ──> xdecodetask.h
//        │            └──> xencode.h
//        ├── xsws.h
//        └── xvideoview.h ──> xsdl.h
// ============================================================================

// ---------------------------------------------------------------------------
// 一、标准库（全工程共用，集中在这里，业务头文件不要再重复 include）
// ---------------------------------------------------------------------------
#include <atomic>				// std::atomic       跨线程标志
#include <chrono>				// 时间
#include <condition_variable>	// 队列等待/唤醒
#include <cstdint>				// int64_t 等定长类型
#include <cstdio>
#include <cstring>
#include <iostream>
#include <list>					// XAVPacketList
#include <memory>				// std::shared_ptr<XPara>  ← 之前缺的就是这个
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>				// XDecode::End() / XEncode::End()

// ---------------------------------------------------------------------------
// 二、FFmpeg 类型前置声明
//
//  这里【只声明不 include】：头文件里全部只用指针/引用，不需要完整定义。
//  这样做的好处：
//    · 编译快，不用每个 .cpp 都把 FFmpeg 的头展开一遍；
//    · 不会把 C 库的宏（比如 FFMIN/FFMAX、av_err2str）泄漏到业务代码里；
//    · 不会因为 extern "C" 写错位置而出现链接错误。
//  真正需要完整类型的 .cpp 自己 include 对应的 FFmpeg 头。
//
//  ⚠ 新增 FFmpeg 类型时，务必同时加到这里，否则就是本次这堆报错的翻版。
// ---------------------------------------------------------------------------
struct AVFormatContext;		// 封装/解封装上下文
struct AVInputFormat;
struct AVOutputFormat;
struct AVIOContext;
struct AVStream;			// 流（set_c 里遍历 streams 用，仅 .cpp 需要完整类型）
struct AVCodecParameters;	// 音视频参数
struct AVCodecContext;		// 编解码上下文
struct AVCodec;				// 编解码器
struct AVPacket;			// 压缩数据包（责任链上传输的就是它）
struct AVFrame;				// 解码后的原始帧   ← 之前漏了这个，导致 xcodec.h/xdecode.h 全线报错
struct AVDictionary;		// 打开选项
struct AVRational;			// 时间基
struct SwsContext;			// 图像缩放上下文（xsws.h 用）

// 本工程自己的类，需要在前面声明（XThread 的接口里用到 XPara）
class XPara;
class XThread;
class XAVPacketList;

// ---------------------------------------------------------------------------
// 三、MSVC 自动链接（集中声明一次，各 .cpp 不必再写 #pragma comment）
//    其他编译器（g++/clang）会忽略 #pragma comment，不影响语法检查。
// ---------------------------------------------------------------------------
#ifdef _MSC_VER
#pragma comment(lib, "avformat.lib")
#pragma comment(lib, "avcodec.lib")
#pragma comment(lib, "avutil.lib")
#endif

// ============================================================================
// 四、日志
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

// ============================================================================
// 五、工具函数（实现都在 xtools.cpp）
// ============================================================================

/// 打印 FFmpeg 错误码对应的可读文本
/// 【修复】原来它声明在 xcodec.h、定义在 xcodec.cpp，
/// 但 xformat.cpp / xdemux.cpp / xtools.cpp 都在用 —— 属于"隐藏依赖"：
/// 谁先 include 到 xcodec.h 谁才能编译，换个顺序就报"未声明"。
/// 现在统一放在公共头里，任何文件都能用。
void PrintErr(int err);

/// 检查 FFmpeg 返回值，非 0 就打印错误并 return 0（只能在返回 bool/int 的函数里用）
#define BERR(err) if (err!=0) { PrintErr(err); return 0; }

/// 毫秒级睡眠
void MSleep(unsigned int ms);

/// 获取当前时间（毫秒，单调递增，用于超时判断）
/// 【修复】原来用 clock()：标准只保证它是 CPU 时间，
/// 线程阻塞在 av_read_frame 里时几乎不增长，在 Linux 上超时判断完全失效。
/// 已改为 steady_clock（实现见 xtools.cpp）。
long long NowMs();

// ============================================================================
// 六、线程基类（责任链节点）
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


// ============================================================================
// 七、音视频参数
// ============================================================================
class XPara
{
public:
	AVCodecParameters* para = nullptr;	// 音视频参数（由本类负责释放）
	AVRational* time_base = nullptr;	// 时间基数
	// 创建对象
	static XPara* Create();
	~XPara();
private:
	// 私有禁止创建栈中对象
	XPara();
};


// ============================================================================
// 八、线程安全 AVPacketList
//
// 在 DecodeTask 中使用：责任链处理函数 XDecodeTask::Do（解封装线程）
// 先把 AVPacket 放入队列，解码线程再从队列里取出来解码 ——
// 用队列把"生产"和"消费"解耦，避免两个线程同时碰解码器。
// ============================================================================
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

	std::list<AVPacket*> pkts_;	// 队列：尾插头出
	size_t max_packets_ = 100;	// 最大列表数量
	size_t dropped_ = 0;		// 累计丢包数，便于观察抓不到关键帧的情况
	std::mutex mux_;			// 互斥锁
	std::condition_variable cv_;	// 【新增】有数据/被清空时唤醒等待者
};

class XTools
{
};
