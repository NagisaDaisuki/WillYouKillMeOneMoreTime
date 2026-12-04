#pragma once
#include <memory>		// std::shared_ptr<XPara> pending_para_
#include <mutex>		// mux_

#include "xtools.h"		// 直接基类 XThread、XAVPacketList
#include "xdecode.h"	// 成员 XDecode

// ============================================================================
// 【本文件的问题与修复】
//
//  1. Do() 用 pkt->stream_index != 0 判断视频流：硬编码 0，
//     流顺序一变（音频在前）或重连后索引变化就会把视频包全丢掉
//
//  2. Send 失败时直接丢包：EAGAIN 是"缓冲满、稍后重发"，不是坏包，
//     丢掉就是实实在在的丢帧
//
//  3. 每个包只 Recv 一次：一个包可能解出多帧，也可能需要多包才出一帧。
//     多余的帧积压在解码器内部 → 延迟越滚越大 → 最后 Send 一直 EAGAIN
//
//  4. 断流重连后既不 flush 也不清队列，也不重建解码器 → 花屏/报错
//
//  5. 每轮回 sleep(1ms) 轮询队列，空转烧 CPU
// ============================================================================
class XDecodeTask :
    public XThread
{
public:
    // 【修复】派生类析构必须先 Stop()，再让成员析构
    ~XDecodeTask() override;
    
    /// <summary>
    /// 打开解码器
    /// </summary>
    /// <param name="para">音视频参数</param>
    /// <param name="stream_index">要解码的视频流索引（由解封装端提供，不要硬编码 0）</param>
    /// <returns></returns>
    bool Open(AVCodecParameters* para, int stream_index = 0);

    // 责任链处理函数（在解封装线程里被调用）
    void Do(AVPacket* pkt) override;

    // 责任链"重置"事件（断流/重连后由上游广播下来）
    void OnReset() override;

    // 责任链"参数变更"事件
    void OnParamChanged(XPara* para) override;

    // 线程主函数
    void Main() override;

    /// 队列丢包统计，方便排查"抓不到关键帧"
    size_t dropped_packets() { return pkt_list_.dropped(); }

private:
    /// 用参数创建/重建解码器（调用者需持 mux_）
    bool BuildCodec(AVCodecParameters* para);

    /// 在解码线程内处理"待重建/待 flush"请求（避免和 Send/Recv 抢解码器上下文）
    void ApplyPending();

    /// 把解码器内部已解出的帧全部取走，返回取到的帧数
    int DrainFrames();

    std::mutex mux_;
    XDecode decode_;
    XAVPacketList pkt_list_;    // AVPacket 队列
    AVFrame* frame_ = nullptr;  // 解码后存储 frame

    int stream_index_ = 0;      // 【新增】目标视频流索引

    // 【新增】跨线程的"请求标志"：上游只负责置位，真正的动作在本线程里做。
    // 这样重建解码器/flush 不会和 Send/Recv 抢同一个 AVCodecContext。
    bool need_flush_ = false;
    bool need_reopen_ = false;
    std::shared_ptr<XPara> pending_para_;
};
