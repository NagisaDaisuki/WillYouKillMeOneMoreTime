#pragma once
#include "xtools.h"
#include "xmux.h"
#include <mutex>
#include <deque>
#include <condition_variable>

/// <summary>
/// 媒体封装任务（责任链末端）
/// 数据流：解封装线程 Do() -> pkts_ 队列 -> 封装线程 Main() -> 写文件
///
/// 注意：mux_ 只保护队列。锁内绝对不做 IO、也不 MSleep。
/// 之前是"持锁写盘 + 持锁 MSleep 轮询"，一旦 Main 在锁内阻塞，
/// 所有需要这把锁的操作（RescaleTime / WriteEnd / set_c）都会被卡住，
/// 表现为几秒钟只写进几个包（文件 10KB、黑屏）。
/// </summary>
class XMuxTask :
    public XThread
{
public:
    void Main() override;

    /// <summary>
    /// 打开封装文件
    /// </summary>
    /// <param name="url">输出地址</param>
    /// <param name="video_para">视频参数</param>
    /// <param name="video_time_base">视频时间基数</param>
    /// <param name="audio_para">音频参数</param>
    /// <param name="audio_time_base">音频时间基数</param>
    /// <param name="video_src_index">视频在解封装中的流索引</param>
    /// <param name="audio_src_index">音频在解封装中的流索引</param>
    /// <returns></returns>
    bool Open(const char* url,
        AVCodecParameters* video_para = nullptr,
        AVRational* video_time_base = nullptr,
        AVCodecParameters* audio_para = nullptr,
        AVRational* audio_time_base = nullptr,
        int video_src_index = 0,
        int audio_src_index = 1);

    // 接收数据（由解封装线程调用）
    void Do(AVPacket* pkt) override;

private:
    XMux xmux_;
    std::mutex mux_;                 // 只保护 pkts_ 队列
    std::condition_variable cv_;     // 队列有数据或要退出时唤醒，替代 MSleep 轮询
    std::deque<AVPacket*> pkts_;     // AVPacket 队列（存 av_packet_ref 出来的副本）

    int video_src_index_ = 0;        // 视频在 输入(解封装) 中的索引
    int audio_src_index_ = 1;        // 音频在 输入(解封装) 中的索引
    int video_dst_index_ = -1;       // 视频在 输出(封装) 中的索引
    int audio_dst_index_ = -1;       // 音频在 输出(封装) 中的索引

    XRational video_src_time_base_{ 0, 1 };  // 输入视频时间基
    XRational audio_src_time_base_{ 0, 1 };  // 输入音频时间基

    long long video_begin_pts_ = -1; // 原视频起始 pts，用于把首帧归零
    long long audio_begin_pts_ = -1; // 原音频起始 pts
    bool got_key_ = false;           // 是否已经等到第一个关键帧
    int written_ = 0;                // 已写入包数（打印统计用）
};
