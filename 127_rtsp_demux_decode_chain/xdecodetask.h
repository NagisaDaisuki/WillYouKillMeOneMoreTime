#pragma once
#include "xtools.h"
#include "xdecode.h"

class XDecodeTask :
    public XThread
{
public:
    
    /// <summary>
    /// 打开解码器
    /// </summary>
    /// <param name="para"></param>
    /// <returns></returns>
    bool Open(AVCodecParameters* para);

    // 责任链处理函数
    void Do(AVPacket* pkt) override;

    // 线程主函数
    void Main() override;

private:
    std::mutex mux_;
    XDecode decode_;
	XAVPacketList pkt_list_; // AVPacket 队列
    AVFrame* frame_ = nullptr; // 解码后存储 frame
};

