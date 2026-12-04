#include "xdecode.h"
#include <iostream>
#include <thread>
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/opt.h>
}

// 预�理指令导入�

///////////////////////////////////////////
/// 发�解�
///////////////////////////////////////////
int XDecode::Send(const AVPacket* pkt)
{
	std::unique_lock<std::mutex> lock(mtx_);
	if (!c_) return XCODEC_ERROR;

	auto re = avcodec_send_packet(c_, pkt);
	if (re == 0) return XCODEC_OK;

	// 【修复�EAGAIN �"正常"的反馈：解码器内部缓冲满了，
	// �要先把帧取走（avcodec_receive_frame）再来重发这�包，
	// 绝�不能把包丢掉�
	if (re == AVERROR(EAGAIN))
		return XCODEC_AGAIN;

	if (re == AVERROR_EOF)
		return XCODEC_ERROR;

	// 其余才是真的错�，打印后由上层跳过这��
	PrintErr(re);
	return XCODEC_ERROR;
}

///////////////////////////////////////////
/// 获取编码
///////////////////////////////////////////
bool XDecode::Recv(AVFrame* frame)
{
	std::unique_lock<std::mutex> lock(mtx_);
	if (!c_) return false;

	// 【修复�注意：avcodec_receive_frame 返回 AVERROR(EAGAIN) 表示
	// "还需要更多输入包"，是正常状�，不应该当错�打印或�理�
	// 这里�返回 bool，调用方� while(Recv()) 抽干即可�

	// 【软解�：直接解码到用户传进来� frame �
	if (!c_->hw_device_ctx)
	{
		auto re = avcodec_receive_frame(c_, frame);
		if (re == 0) return true;
		return false;	// 失败直接返回，不能动原frame
	}

	// 【硬解�：分配��临时的硬� frame 接收显存数据
	AVFrame* tmp_hw_frame = av_frame_alloc();
	if (!tmp_hw_frame) return false;

	auto re = avcodec_receive_frame(c_, tmp_hw_frame);
	if (re == 0)
	{
		// 显存�内存，转移到用户� frame �
		re = av_hwframe_transfer_data(frame, tmp_hw_frame, 0);
		av_frame_free(&tmp_hw_frame); // 临时�件帧用完必须立刻释放
		if (re != 0)
		{
			PrintErr(re);
			return false;
		}
		return true;
	}
	// �解失�(如EAGAIN)的清�
	av_frame_free(&tmp_hw_frame);
	return false;
}

///////////////////////////////////////////
/// 清空解码器内部缓�
///////////////////////////////////////////
void XDecode::Flush()
{
	std::unique_lock<std::mutex> lock(mtx_);
	if (!c_) return;
	// avcodec_flush_buffers �丢弃内部参�帧/缓存的帧，不释放上下文，
	// �以不�要重� avcodec_open2，可以直接继�解码
	avcodec_flush_buffers(c_);
}

///////////////////////////////////////////
/// 获取缓存
///////////////////////////////////////////
std::vector<AVFrame*> XDecode::End()
{	
	std::vector<AVFrame*> res{};
	// 取出缓存当中的数�
	std::unique_lock<std::mutex> lock(mtx_);
	if (!c_) return res;

	int ret = avcodec_send_packet(c_, NULL);
	if (ret < 0 && ret != AVERROR_EOF) return res;

	while (true) {
		AVFrame* out_frame = nullptr;
		// 这里如果使用�件加速�先把硬件帧(显存�)�
		// 调用 av_hwframe_transfer_data �换后
		// � push_back � res �后把原来的硬件帧
		// free�
		if (!c_->hw_device_ctx) // ��
		{
			out_frame = av_frame_alloc();
			ret = avcodec_receive_frame(c_, out_frame);
			if (ret < 0) 
			{
				av_frame_free(&out_frame);
				break;
			}
		}
		else // ��
		{
			AVFrame* hw_frame = av_frame_alloc();
			ret = avcodec_receive_frame(c_, hw_frame); 
			if (ret < 0)
			{
				av_frame_free(&hw_frame);// 失败，释放硬件帧
				break;
			}
			out_frame = av_frame_alloc();
			ret = av_hwframe_transfer_data(out_frame, hw_frame, 0);
			av_frame_free(&hw_frame); //  �件帧用完立刻�毁，不�成�
			if (ret != 0)
			{
				PrintErr(ret);
				av_frame_free(&out_frame); // �换失败，释放�件帧
				break;
			}
		}
		res.push_back(out_frame);
		std::cout << out_frame->format << "-" << std::flush;
	}

	return res;
}

///////////////////////////////////////////
/// 初�化�件加� 初�� 4 -> AV_HWDEVICE_TYPE_DXVA2
///////////////////////////////////////////
bool XDecode::initHW(int type)
{
	std::unique_lock<std::mutex> lock(mtx_);
	if (!c_) return false;

	AVBufferRef* hw_device_ctx = nullptr;	// �件加速上下文
	auto re = av_hwdevice_ctx_create(&hw_device_ctx,(AVHWDeviceType)type, NULL, NULL, 0);
	if (re != 0)
	{
		PrintErr(re);
		return false;
	}
	c_->hw_device_ctx = hw_device_ctx; // 设置�件加�
	std::cout << "Hardware Acceleration: " << type << std::endl;
	return true;
}
