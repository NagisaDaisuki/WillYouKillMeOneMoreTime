#pragma once
#include <thread>
#include <iostream>
#include <mutex>
#include <list>

// 前置声明
struct AVPacket;
struct AVFrame;
struct AVCodecParameters;
struct AVRational;

// 日志级别 DEBUG INFO ERROR FATAL
enum XLogLevel 
{
	XLOG_TYPE_DEBUG,
	XLOG_TYPE_INFO,
	XLOG_TYPE_ERROR,
	XLOG_TYPE_FATAL,
};
#define LOG_MIN_LEVEL XLOG_TYPE_DEBUG
#define XLOG(s,level) \
		if (level>=LOG_MIN_LEVEL) \
		std::cout<<level<<":"<<__FILE__<<":"<<__LINE__<<\
		":\n"<<s<<std::endl;
#define LOGDEBUG(s) XLOG(s,XLOG_TYPE_DEBUG)
#define LOGINFO(s) XLOG(s,XLOG_TYPE_INFO)
#define LOGERROR(s) XLOG(s,XLOG_TYPE_ERROR)
#define LOGFATAL(s) XLOG(s,XLOG_TYPE_FATAL)

// 自定义睡眠函数
void MSleep(unsigned int ms);

// 获取当前时间函数
long long NowMs();

// 释放 Frame 函数 由用户调用
void XFreeFrame(AVFrame** frame);

class XThread {
public:
	/// <summary>
	/// 启动线程接口
	/// </summary>
	virtual void Start();
	
	/// <summary>
	/// 停止线程接口（设置退出标志，等待线程退出）
	/// 直接终止线程会导致数据丢失，比如视频录制尾部moov
	/// 写入失败导致视频文件失效
	/// </summary>
	virtual void Stop();

	/// <summary>
	/// 执行任务函数，需要重载（线程安全）
	/// </summary>
	/// <param name="pkt"></param>
	virtual void Do(AVPacket* pkt);

	/// <summary>
	/// 传递参数到下一个责任链函数（线程安全）
	/// </summary>
	/// <param name="pkt"></param>
	virtual void Next(AVPacket* pkt);

	// 设置责任链下一个节点（线程安全）
	void set_next(XThread* xt)
	{
		std::unique_lock<std::mutex> lock(m_);
		next_ = xt; // 指定下一个节点
	}

protected:
	/// <summary>
	/// 线程入口函数
	/// 纯虚函数 要求继承者必须重载
	/// 不重载就为抽象类不能实例化对象
	/// XThread 本身为抽象类
	/// </summary>
	virtual void Main() = 0;
	// 标志线程退出
	bool is_exit_ = false;
	
	// 线程索引号
	int index_ = 0;

	private:
	std::thread th_;
	std::mutex m_;
	XThread* next_ = nullptr;	// 责任链下一个节点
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
/// 避免多线程同时访问 AVPacketList 导致崩溃
/// </summary>
class XAVPacketList 
{
public:
	AVPacket* Pop();
	void Push(AVPacket* pkt);
private:
	std::list<AVPacket*> pkts_; // 队列：尾插头出
	int max_packets_ = 100; // 最大列表数量
	std::mutex mux_; // 互斥锁
};

class XTools
{
};

