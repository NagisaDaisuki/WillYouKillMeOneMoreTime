#include "xtools.h"
#include <sstream>

void MSleep(unsigned int ms) 
{
	auto beg = clock();
	for (int i = 0; i < ms; ++i) 
	{
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
		if ((clock() - beg) / (CLOCKS_PER_SEC / 1000) >= ms)
			break;
	}
}

long long NowMs() 
{
	return clock() / (CLOCKS_PER_SEC / 1000);
}


// 启动线程
void XThread::Start() 
{
	std::unique_lock<std::mutex> lock(m_);
	static int i = 0;
	i++;
	index_ = i;
	is_exit_ = false;
	// 启动线程
	th_ = std::thread(&XThread::Main, this);
	std::stringstream ss;
	ss << "XThread::Start(): " << index_ << "\n";
	LOGINFO(ss.str());
	// th_.detach();	// 子线程和主线程分离
}

// 停止线程（设置退出标志，等待线程退出）
void XThread::Stop() 
{
	std::stringstream ss;
	ss << "XThread::Stop() begin: " << index_ << "\n";
	
	LOGINFO(ss.str());

	is_exit_ = true;
	if (th_.joinable()) // 判断线程是否可以等待
		th_.join();		// 等待子线程退出
	
	ss.str("");
	ss << "XThread::Stop() end: " << index_ << "\n";
	LOGINFO(ss.str());
}

