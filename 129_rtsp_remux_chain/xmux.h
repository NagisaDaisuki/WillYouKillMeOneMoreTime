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
    /// </summary>
    /// <param name="pkt">要写入的</param>
    /// <returns></returns>
    bool Write(AVPacket* pkt);

    bool WriteEnd();

    // 音视频时间基数
    void set_src_video_time_base(AVRational* tb); 
    void set_src_audio_time_base(AVRational* tb);

    ~XMux();
private:
	AVRational* src_video_time_base_ = nullptr; // 视频时间基数
    AVRational* src_audio_time_base_ = nullptr; // 音频时间基数

	long long begin_video_pts_ = -1; // 原视频开始 pts
	long long begin_audio_pts_ = -1; // 原音频开始 pts
};

