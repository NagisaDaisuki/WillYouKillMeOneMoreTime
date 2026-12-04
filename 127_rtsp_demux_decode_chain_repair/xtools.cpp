#include "xtools.h"

// 【依赖】这两个标准库原来是由 xtools.h "顺带"提供的（那时它 import 一堆标准库），
// 现在公共头只留自己用得到的，所以哪个 .cpp 用就由哪个 .cpp include。
#include <chrono>	// steady_clock / duration_cast
#include <sstream>	// std::stringstream（Start/Stop 里打印线程号）

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/error.h>
}

// 打印 FFmpeg 错误码
// 【修复】原来定义在 xcodec.cpp，但 xtools.cpp / xformat.cpp / xdemux.cpp 都在调用它。
// 那是"隐藏依赖"：能不能链接上取决于链接顺序和文件是否被编进工程。
// 现在挪到工具层（它本来就是工具函数），声明在 xtools.h，任何文件都能直接用。
void PrintErr(int err)
{
	char buf[1024] = { 0 };
	av_strerror(err, buf, sizeof(buf) - 1);
	std::cerr << buf << std::endl;
}

// ---------------------------------------------------------------------------
// 【修复】MSleep / NowMs 原来用 clock() 实现。
// clock() 在 MSVC 上返回"进程启动以来的墙钟时间"，但标准只保证它是 CPU 时间；
// 在 POSIX 平台上它是真正的 CPU 时间 —— 线程阻塞在 av_read_frame 里时
// CPU 时间几乎不增长，超时判断永远不成立，断线检测整条链就失效了。
// 这里统一换成 steady_clock（单调、不受系统时间调整影响）。
// ---------------------------------------------------------------------------
void MSleep(unsigned int ms)
{
	std::this_thread::sleep_for(std::chrono::milliseconds(ms));
}

long long NowMs()
{
	using namespace std::chrono;
	return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}


// 启动线程
void XThread::Start()
{
	std::unique_lock<std::mutex> lock(life_m_);

	// 【修复】防止重复 Start：th_ 还是 joinable 时再给它赋一个新 std::thread，
	// 标准规定会直接 std::terminate（进程崩溃，没有任何提示）
	if (th_.joinable())
	{
		LOGERROR("XThread::Start(): 线程已在运行，忽略重复调用");
		return;
	}

	static std::atomic<int> s_index{ 0 };
	index_ = ++s_index;
	is_exit_ = false;	// 必须在建线程之前置位，否则新线程可能一进去就看到 true

	// 启动线程
	th_ = std::thread(&XThread::Main, this);

	std::stringstream ss;
	ss << "XThread::Start(): " << index_ << "\n";
	LOGINFO(ss.str());
}

// 停止线程（设置退出标志，等待线程退出）
void XThread::Stop()
{
	int idx = 0;
	std::thread t;
	{
		std::unique_lock<std::mutex> lock(life_m_);
		idx = index_;
		// 【修复】is_exit_ 是 atomic，置位对工作线程立即可见
		is_exit_ = true;

		if (th_.joinable())
		{
			if (th_.get_id() == std::this_thread::get_id())
			{
				// 在工作线程内部调 Stop()：join 自己会抛异常/死锁，只能 detach
				th_.detach();
				LOGERROR("XThread::Stop(): 在工作线程内部调用，已 detach");
				return;
			}
			// 【修复】把线程对象搬到锁外再 join。
			// join 可能耗时很久（比如线程正阻塞在 av_read_frame 里等超时），
			// 持锁 join 会把并发的 Start()/Stop() 一起卡住
			t = std::move(th_);
		}
	}

	if (t.joinable())
	{
		std::stringstream ss;
		ss << "XThread::Stop() begin: " << idx << "\n";
		LOGINFO(ss.str());

		t.join();	// 等待子线程退出

		ss.str("");
		ss << "XThread::Stop() end: " << idx << "\n";
		LOGINFO(ss.str());
	}
}

XThread::~XThread()
{
	// 兜底：正常流程里派生类析构函数已经 Stop 过，这里基本是空操作。
	// 但万一有人忘了 Stop，std::thread 析构时若仍 joinable 会直接 std::terminate，
	// 所以这里再停一次。真正的正确做法是在派生类析构里显式 Stop()。
	Stop();
}

void XThread::Do(AVPacket* pkt)
{
	// 【修复】原来的空实现会"静默吞包"，链上一个环节忘了重载 Do，
	// 数据就凭空消失了且没有任何提示。这里至少发一条日志。
	LOGERROR("XThread::Do(): 基类未重载，数据被丢弃（责任链最后一个节点应重载 Do）");
}

void XThread::Next(AVPacket* pkt)
{
	// 【修复】关键改动：只在"取下游指针"这一瞬间与 set_next 同步，
	// 拿到指针后立刻释放，然后才调用下游的 Do()。
	//
	// 原实现是 std::unique_lock<std::mutex> lock(m_); next_->Do(pkt);
	// 也就是"持着锁跑完下游整条链"：
	//   · 下游一慢（入队、渲染、写文件），上游的锁就一直被占着，
	//     主线程调 set_next() 会被卡住；
	//   · std::mutex 不可重入，链条一旦形成回环（Do 里再回调自己/上游）
	//     立刻自死锁。
	XThread* n = next_.load(std::memory_order_acquire);
	if (n)
		n->Do(pkt);
}

void XThread::OnReset()
{
	// 默认行为：自己不关心，继续把事件往链下传
	NextReset();
}

void XThread::OnParamChanged(XPara* para)
{
	NextParam(para);
}

void XThread::NextReset()
{
	XThread* n = next_.load(std::memory_order_acquire);
	if (n)
		n->OnReset();
}

void XThread::NextParam(XPara* para)
{
	XThread* n = next_.load(std::memory_order_acquire);
	if (n)
		n->OnParamChanged(para);
}


XPara* XPara::Create()
{
	return new XPara();
}


XPara::XPara()
{
	para = avcodec_parameters_alloc();
	time_base = new AVRational();
}


XPara::~XPara()
{
	if (para)
	{
		avcodec_parameters_free(&para);
	}
	if (time_base)
	{
		delete time_base;
		time_base = nullptr;
	}

}

// ---------------------------------------------------------------------------
// XAVPacketList
// ---------------------------------------------------------------------------
XAVPacketList::~XAVPacketList()
{
	// 【修复】原来没有析构清理，线程退出时队列里残留的包（最多 max_packets_ 个）
	// 永远不会被释放 → 内存泄漏
	Clear();
}

AVPacket* XAVPacketList::Pop(int timeout_ms)
{
	std::unique_lock<std::mutex> lock(mux_);

	// 【修复】条件变量等待代替轮询：
	// 原实现是 Pop() 空了就返回 nullptr，由调用者 sleep(1ms) 再试，
	// 空转烧 CPU，而且 Stop() 的响应精度也被这个 sleep 卡住。
	// wait_for 在没有数据时让出 CPU，有数据时 Push 会 notify 唤醒。
	if (!cv_.wait_for(lock, std::chrono::milliseconds(timeout_ms),
		[this] { return !pkts_.empty(); }))
	{
		return nullptr;	// 超时：队列仍然为空
	}

	if (pkts_.empty()) return nullptr;
	auto pkt = pkts_.front();
	pkts_.pop_front();
	return pkt;
}

bool XAVPacketList::Push(AVPacket* pkt)
{
	if (!pkt) return false;

	// 生成新的 AVPacket 对象，引用计数+1
	// 引用计数共享底层数据，不拷贝像素，线程安全；
	// 这样上游在 Next() 返回后立刻 av_packet_unref(pkt) 也不会影响队列里的副本
	AVPacket* p = av_packet_alloc();
	if (!p) return false;
	if (av_packet_ref(p, pkt) < 0)
	{
		// 【修复】原代码完全不检查 av_packet_alloc/av_packet_ref 的返回值，
		// 失败时会把野指针塞进队列
		av_packet_free(&p);
		return false;
	}

	{
		std::unique_lock<std::mutex> lock(mux_);
		if (pkts_.size() >= max_packets_)
		{
			// 【修复】丢弃策略重写，详见 DropOneGop 注释
			DropOneGop();
		}
		pkts_.push_back(p);
	}

	cv_.notify_one();	// 唤醒正在 Pop 里等待的消费线程
	return true;
}

void XAVPacketList::Clear()
{
	{
		std::unique_lock<std::mutex> lock(mux_);
		for (auto p : pkts_)
		{
			av_packet_free(&p);
		}
		pkts_.clear();
	}
	cv_.notify_all();
}

size_t XAVPacketList::size()
{
	std::unique_lock<std::mutex> lock(mux_);
	return pkts_.size();
}

size_t XAVPacketList::dropped()
{
	std::unique_lock<std::mutex> lock(mux_);
	return dropped_;
}

void XAVPacketList::DropOneGop()
{
	// 【修复】原实现的丢弃逻辑是：
	//     if (队头是关键帧) { 丢掉这一个关键帧; return; }
	//     while (队头不是关键帧) { 丢掉; }
	// 第一个分支只丢掉"关键帧自己"，后面的 P/B 帧全部留着，
	// 而它们已经失去了参考帧 —— 解码器拿到只会报错刷屏，
	// 这和注释里写的"将关键帧后一段 GOP 全部清理"完全不符。
	//
	// 正确做法：从队头一直丢到"下一个关键帧之前"，丢完队列头部依然是
	// 一个可以独立解码的关键帧。
	size_t n = 0;
	bool found = false;
	for (auto it = pkts_.begin(); it != pkts_.end(); ++it, ++n)
	{
		if (n > 0 && ((*it)->flags & AV_PKT_FLAG_KEY))
		{
			found = true;
			break;
		}
	}

	// 队列里迟迟等不到下一个关键帧（码流 GOP 特别长 / 关键帧丢失），
	// 只丢最旧的一包，避免把队列一次性清空导致画面彻底停住
	if (!found) n = 1;

	while (n-- > 0 && !pkts_.empty())
	{
		av_packet_free(&pkts_.front());
		pkts_.pop_front();
		++dropped_;
	}
}
