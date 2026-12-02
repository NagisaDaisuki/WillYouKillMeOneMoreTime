#pragma once
#include "xformat.h"

/// <summary>
/// 媒体封装类
/// </summary>

class XMux :
    public XFormat
{
public:
    /// <summary>
    /// 打开封装
    /// </summary>
    /// <param name="url">地址</param>
    /// <returns></returns>
    static AVFormatContext* Open(const char* url,
        AVCodecParameters* video_para = nullptr,
        AVCodecParameters* audio_para = nullptr);
    
    /// <summary>
    /// 写入头部信息
    /// </summary>
    /// <returns>写入成功返回 true</returns>
    bool WriteHeader();

    /// <summary>
    /// 写入Pkt
    /// 注意：这里只负责写盘，时间基换算(RescaleTime)由调用方在锁外完成，
    /// 不要把 begin_pts / RescaleTime 混进来，否则 offset 会被扣两次
    /// </summary>
    /// <param name="pkt">要写入的</param>
    /// <returns></returns>
    bool Write(AVPacket* pkt);

    bool WriteEnd();

    // 音视频时间基数（输入侧）
    void set_src_video_time_base(AVRational* tb); 
    void set_src_audio_time_base(AVRational* tb);

    ~XMux();
private:
	AVRational* src_video_time_base_ = nullptr; // 视频时间基数
    AVRational* src_audio_time_base_ = nullptr; // 音频时间基数
};
